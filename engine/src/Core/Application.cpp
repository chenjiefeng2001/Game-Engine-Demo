#include "Engine/Application.h"
#include "Engine/Core/IRenderContext.h"
#include "Engine/Core/IWindow.h"
#include "Engine/Core/Input.h"
#include "Engine/Core/RenderResources/IndexBuffer.h"
#include "Engine/Core/RenderResources/Shader.h"
#include "Engine/Core/RenderResources/Texture.h"
#include "Engine/Core/RenderResources/TextureManager.h"
#include "Engine/Core/RenderResources/VertexArray.h"
#include "Engine/Core/RenderResources/VertexBuffer.h"
#include "Engine/Core/Resources/FileWatcher.h"
#include "Engine/Core/Resources/ResourceManager.h"
#include "Engine/Platform/PlatformUtils.h"
#include "Engine/Core/Log.h"
#include "Engine/UIManager.h"
#include "Engine/Profiler.h"
#include "Engine/MemoryTracker.h"

// 内存泄露检测
#if defined(_DEBUG) && defined(_WIN32)
#include <crtdbg.h>
#endif
#include "Engine/ConsoleCommandRegistry.h"
#include "Engine/ConsolePanel.h"
#include "Engine/DockspaceBuilder.h"
#include "Engine/Debug/CrashHandler.h"
#include "Engine/Debug/ScreenshotCapture.h"
#include "Engine/Editor/EditorCamera.h"
#include "Engine/Editor/ViewportPanel.h"
#include "Engine/OpenGL/OpenGLFramebuffer.h"
#include "Engine/OpenGL/OpenGLContext.h"
#include "Engine/OpenAL/OpenALAudioEngine.h"
#include "Engine/Rendering/HiZPyramid.h"
#include "Engine/Rendering/IBLBaker.h"
#include "Engine/Rendering/LightProbeAtlasLayout.h"
#include "Engine/Rendering/PostProcessPipeline.h" // GetJitterOffset (TAA)
#include "Engine/Rendering/GPUParticleSystem.h"
#include "Engine/Core/PostProcessingDebug.h"       // AAType
// HRC-3 P1：production scene render（sprite batch 路径）。刻意**不**引入
// ViewportPanel / EngineEditor 的任何渲染依赖（P1-H1 / P1-H2）。
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/RHI/SceneRenderer.h"
#include "Engine/Core/RHI/MeshRenderer.h"
#include "Engine/Core/RHI/IRHIDevice.h"
#include "Engine/Rendering/DebugDraw/DebugDraw.h"
#include "Engine/Rendering/DebugDraw/OpenGL/OpenGL46DebugDrawRenderer.h"
#include "Engine/Rendering/RenderGraph.h"
#include "Engine/Core/RHI/GL46AZDODevice.h"
#include "Engine/Rendering/TransientHeap.h"
#include "Engine/Core/Renderer/PerspectiveCamera.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Animation/SkinningComponent.h"
#include "Engine/Core/GameObject/SpriteComponent.h"
#include "Engine/Core/GameObject/ColliderComponent.h"
#include "Engine/Core/GameObject/CameraComponent.h"
#include "Engine/Core/GameObject/LightComponent.h"
#include "Engine/Core/GameObject/LightProbeComponent.h"
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include "Engine/Core/RHI/RenderQueue.h"
#include "Engine/Core/RHI/RenderCommand.h"
#include "Engine/Editor/ScreenGizmoGeometry.h"
#include "Engine/Core/Renderer/OrthographicCamera.h"
#include "Engine/Core/Renderer/SpriteBatch.h"
#include <thread>
#include <chrono>
#include <cmath>
#include <algorithm>
#include <array>
#include <cstdio>
#include <map>
#include <imgui.h>

namespace Engine {

namespace {
constexpr const char* kEngineSettingsPath =
    "assets/config/engine_settings.json";
}

// 静态成员定义
ConsolePanel* Application::s_ConsolePanel = nullptr;
Application* Application::s_Instance = nullptr;

// 供 CrashHandler 在崩溃时读取子系统分配器状态
StackAllocator* g_SubsystemAllocator = nullptr;

bool Application::IsSubsystemAllocatorPresent() {
  return g_SubsystemAllocator != nullptr;
}

Application::Application(IGraphicsFactory &factory, bool headless)
    : m_Factory(factory), m_TextureManager(factory), m_Headless(headless) {
  s_Instance = this;
  WireMenuManagerCallbacks();

  m_SubsystemManager.Add("Window", SubsystemPhase::Platform,
                         [this]() { return InitWindow(); });

  m_SubsystemManager.Add("Camera", SubsystemPhase::Graphics,
                         [this]() { return InitCamera(); });

  m_SubsystemManager.Add(
      "UI", SubsystemPhase::Graphics, [this]() { return InitUI(); },
      []() { UIManager::Shutdown(); });

  // ── 统一资源管理器（在窗口和图形上下文就绪后初始化） ──
  m_SubsystemManager.Add(
      "ResourceManager", SubsystemPhase::Resources,
      [this]() {
        if (m_Headless) return true;
        ResourceManager::Init(m_Factory);
        return ResourceManager::Get() != nullptr;
      },
      [this]() {
        if (!m_Headless) ResourceManager::Shutdown();
      });

  // ── 文件监视器（用于热加载） ──
  m_SubsystemManager.Add(
      "FileWatcher", SubsystemPhase::Resources,
      [this]() {
        if (m_Headless) return true;
        FileWatcher::Init();
        return FileWatcher::Get() != nullptr;
      },
      [this]() {
        if (!m_Headless) FileWatcher::Shutdown();
      });

  // ── 音频（canonical IAudioEngine；无设备时 fail-soft 继续启动）──
  m_SubsystemManager.Add(
      "Audio", SubsystemPhase::Resources,
      [this]() { return InitAudio(); },
      [this]() { ShutdownAudio(); });

  m_SubsystemManager.Add("Shader", SubsystemPhase::Resources,
                         [this]() { return InitShader(); });

  m_SubsystemManager.Add(
      "Texture", SubsystemPhase::Assets,
      [this]() {
        if (m_Headless) return true;
        m_Texture = m_TextureManager.Load("assets/textures/test.png");
        return m_Texture != nullptr;
      },
      [this]() { m_Texture.reset(); });

  m_SubsystemManager.Add("VertexData", SubsystemPhase::Assets,
                         [this]() { return InitVertexData(); });
}

Application::~Application() {
  if (m_Headless) {
    Shutdown();
  }
  if (s_Instance == this) s_Instance = nullptr;
  g_SubsystemAllocator = nullptr;
  CrashHandler::Shutdown();
}

bool Application::RequestQuit() {
  if (!m_Window) return false;
  m_Window->SetShouldClose(true);
  return true;
}

void Application::SetWindowForTesting(std::unique_ptr<IWindow> window) {
  m_Window = std::move(window);
}

void Application::SetActiveSettingsPathForTesting(const std::string& path) {
  m_SettingsPath = path;
}

bool Application::InitializeHeadless() {
  if (!m_Headless) return false;
  if (m_Initialized) return true;
  if (m_ShutdownComplete) return false;

  Log::Init();
  m_Factory.SetAllocator(&m_SubsystemAllocator);
  g_SubsystemAllocator = &m_SubsystemAllocator;
  CrashHandler::Init("crashes");

  if (!m_SubsystemManager.Initialize()) {
    Shutdown();
    return false;
  }
  Time::Init();
  OnStartup();
  m_Initialized = true;
  return true;
}

bool Application::PumpOneFrame(float32 dt) {
  if (!m_Headless || !m_Initialized || !std::isfinite(dt) || dt < 0.0f) {
    return false;
  }
  InternalUpdate(dt);
  return true;
}

void Application::Shutdown() {
  if (m_ShutdownComplete) return;
  // Detach the Hi-Z callback (it captures this) before anything else
  // can run the renderer during teardown.
  if (m_Production3DMeshRenderer && m_ProductionHiZCallbackInstalled) {
    m_Production3DMeshRenderer->SetHiZOcclusionTest(nullptr);
    m_ProductionHiZCallbackInstalled = false;
  }
  // E2.3: release the baked IBL textures while the GL context is still
  // current, and detach the renderer's non-owning pointer first so it can
  // never outlive the baker during teardown.
  if (m_Production3DMeshRenderer) {
    m_Production3DMeshRenderer->SetIBL(nullptr);
  }
  if (m_ProductionParticles) {
    m_ProductionParticles->Shutdown();
    m_ProductionParticles.reset();
  }
  m_ProductionParticlesEnabled = false;
  m_ProductionParticleDepthView.reset();
  m_ProductionParticleDepthViewId = 0;
  if (m_ProductionIBLBaker) {
    m_ProductionIBLBaker.reset();
    m_ProductionIBLBaked = false;
    m_ProductionIBLSourcePath.clear();
  }
  // v1.49: release the material-preview target while GL is still current.
  if (m_GL) {
    if (m_MaterialPreviewFbo != 0) {
      m_GL->DeleteFramebuffers(1, &m_MaterialPreviewFbo);
      m_MaterialPreviewFbo = 0;
    }
    if (m_MaterialPreviewColorTex != 0) {
      m_GL->DeleteTextures(1, &m_MaterialPreviewColorTex);
      m_MaterialPreviewColorTex = 0;
    }
    if (m_MaterialPreviewDepthTex != 0) {
      m_GL->DeleteTextures(1, &m_MaterialPreviewDepthTex);
      m_MaterialPreviewDepthTex = 0;
    }
  }
  m_MaterialPreviewObject.reset();
  m_MaterialPreviewSphere.reset();
  // v1.50: release captured light-probe atlases while GL is still current.
  if (m_GL) {
    for (auto& entry : m_LightProbeBakes) {
      if (entry.second.fbo != 0)
        m_GL->DeleteFramebuffers(1, &entry.second.fbo);
      if (entry.second.colorTex != 0)
        m_GL->DeleteTextures(1, &entry.second.colorTex);
      if (entry.second.depthTex != 0)
        m_GL->DeleteTextures(1, &entry.second.depthTex);
    }
  }
  m_LightProbeBakes.clear();
  // Adapters hold a reference to the DebugDraw service; destroy
  // them before the service (9.262).
  m_PhysicsDebugDraw2DAdapter.reset();
  m_PhysicsDebugDraw3DAdapter.reset();
  if (m_ProductionDebugDraw) {
    m_ProductionDebugDraw->Shutdown();
    m_ProductionDebugDraw.reset();
    m_ProductionDebugDrawReady = false;
  }
  if (m_Initialized) {
    m_SubsystemManager.Shutdown();
    Time::Shutdown();
    m_Initialized = false;
  }
  Audio::SetMaxActiveOneShots(0);
  m_ShutdownComplete = true;
  m_Factory.SetAllocator(nullptr);
  if (s_Instance == this) s_Instance = nullptr;
  g_SubsystemAllocator = nullptr;
}

void Application::RegisterSubsystem(std::string name, SubsystemPhase phase,
                                    std::function<bool()> init,
                                    std::function<void()> shutdown) {
  m_SubsystemManager.Add(std::move(name), phase, std::move(init),
                         std::move(shutdown));
}

bool Application::InitWindow() {
  if (m_Headless) return true;
  // Engine settings drive the production shadow/MSAA tiers below;
  // Load never fails (missing/malformed file falls back to defaults).
  // Same path the editor Preferences window uses, so one file rules.
  m_EngineSettings.Load(kEngineSettingsPath);
  m_SettingsPath = kEngineSettingsPath;
  const EngineSettings::Graphics gfx = m_EngineSettings.GetGraphics();
  int winW = std::max(320, std::min(gfx.windowWidth, 16384));
  int winH = std::max(200, std::min(gfx.windowHeight, 16384));
  // A transient console size (r_resolution) wins over settings, but must
  // stay inside the same Preferences/runtime window range.
  if (m_PendingWindowWidth > 0 && m_PendingWindowHeight > 0) {
    winW = std::clamp(m_PendingWindowWidth, 320, 16384);
    winH = std::clamp(m_PendingWindowHeight, 200, 16384);
  }
  m_PendingWindowWidth = winW;
  m_PendingWindowHeight = winH;
  m_Window = m_Factory.CreateWindow(winW, winH, "Engine");
  if (!m_Window) {
    Log::Error("Failed to create window");
    return false;
  }
  m_Window->SetCursorVisible(m_CursorVisible);
  ApplyEngineSettings(false);
  {
    std::error_code ec;
    m_SettingsLastWrite =
        std::filesystem::last_write_time(kEngineSettingsPath, ec);
  }
  Log::Info("Window created {}x{}", winW, winH);
  return true;
}

bool Application::InitCamera() {
  m_Camera = OrthographicCamera(-1.6f, 1.6f, -0.9f, 0.9f);
  return true;
}

bool Application::InitShader() {
  if (m_Headless) return true;
  m_Shader = m_Factory.CreateShader("assets/shaders/vertex.glsl",
                                    "assets/shaders/fragment.glsl");
  if (!m_Shader) {
    Log::Error("Failed to create shader");
    return false;
  }
  return true;
}

bool Application::InitVertexData() {
  if (m_Headless) return true;
  float vertices[] = {-0.5f, -0.5f, 0.0f, 0.0f, 0.0f, 0.5f, -0.5f,
                      0.0f,  1.0f,  0.0f, 0.5f, 0.5f, 0.0f, 1.0f,
                      1.0f,  -0.5f, 0.5f, 0.0f, 0.0f, 1.0f};
  uint32 indices[] = {0, 1, 2, 2, 3, 0};

  auto vb = m_Factory.CreateVertexBuffer(vertices, sizeof(vertices));
  if (!vb) {
    Log::Error("Failed to create vertex buffer");
    return false;
  }

  auto ib =
      m_Factory.CreateIndexBuffer(indices, sizeof(indices) / sizeof(uint32));
  if (!ib) {
    Log::Error("Failed to create index buffer");
    return false;
  }

  m_VAO = m_Factory.CreateVertexArray();
  m_VAO->AddVertexBuffer(vb);
  m_VAO->SetIndexBuffer(ib);

  Log::Info("Vertex data initialized (4 vertices, 6 indices)");
  return true;
}

bool Application::InitUI() {
  if (m_Headless) return true;
  auto ui = m_Factory.CreateUIManager();
  if (!ui) {
    Log::Error("Failed to create UI manager");
    return false;
  }
  bool ok = UIManager::Init(std::move(ui),
                             m_Window->GetNativeHandle(),
                             m_Window->GetContext());
  if (!ok || !UIManager::IsInitialized()) return false;

  // UI-DPI-1：InitUI 是"窗口已建、UI 刚起"的唯一同步点。
  // GlfwWindow 的 content-scale 回调在窗口构造期就同步过一次（那时 UIManager
  // 还没起，只能 no-op），所以这里必须按当前显示器 DPI 再推一次初值，
  // 否则首帧样式按 1.0x 构建、到用户第一次拖动窗口才跳变。
  const float scale = m_Window->GetContentScale();
  if (scale > 0.0f) {
    UIManager::SetScale(scale);
    Log::Info("UI content scale initialized to {}", scale);
  }
  return true;
}

// ============================================================
// 游戏播放状态控制
// ============================================================

void Application::SetPlaying(bool playing) {
  if (m_IsPlaying == playing) return;
  m_IsPlaying = playing;
  if (playing) {
    // Production contract: entering Play does not force a menu page.
    // The Game Debug flyout is the editor's runtime transport surface, and
    // standalone games own their title/pause flow via GetMenuManager()
    // (for example NavigateTo(Page::MainMenu)). Forcing MainMenu here would
    // freeze the headless EngineHost runtime with no surface to interact with.
    Log::Info("Game mode: PLAYING");
    m_PauseController.ClearAll();
  } else {
    // 回到编辑模式 → 隐藏游戏菜单
    Log::Info("Game mode: STOPPED");
    m_MenuManager.FlushSettings();
    m_MenuManager.Close();
    m_PauseController.ClearAll();
    Input::SetMenuBlockInput(false, false);
  }
}

bool Application::IsSimulationPaused() const {
  return m_IsPlaying && m_PauseController.IsPaused();
}

// ============================================================
// 混合驱动 API
// ============================================================

uint32 Application::RegisterUpdateSubsystem(
    const std::string& name,
    std::function<void(float32)> updateFn,
    const SubsystemConfig& config) {

  // 检查名称冲突
  auto it = m_SubsystemNameMap.find(name);
  if (it != m_SubsystemNameMap.end()) {
    Log::Warn("Subsystem '{}' already registered (ID={}), returning existing ID",
              name, it->second);
    return it->second;
  }

  uint32 id = m_NextSubsystemId++;
  m_SubsystemNameMap[name] = id;

  SubsystemUpdateEntry entry;
  entry.id       = id;
  entry.name     = name;
  entry.updateFn = std::move(updateFn);
  entry.config   = config;
  // 运行时状态初始化为零
  entry.accumulator   = 0.0f;
  entry.timeSinceLast = 0.0f;
  entry.eventPending  = false;

  m_SubsystemEntries[id] = std::move(entry);

  Log::Info("RegisterUpdateSubsystem: '{}' (ID={}, mode={})",
            name, id, static_cast<int>(config.updateMode));
  return id;
}

void Application::UnregisterUpdateSubsystem(uint32 id) {
  auto it = m_SubsystemEntries.find(id);
  if (it == m_SubsystemEntries.end()) {
    Log::Warn("UnregisterUpdateSubsystem: ID={} not found.", id);
    return;
  }

  // 从名称映射中删除
  for (auto nIt = m_SubsystemNameMap.begin();
       nIt != m_SubsystemNameMap.end(); ++nIt) {
    if (nIt->second == id) {
      m_SubsystemNameMap.erase(nIt);
      break;
    }
  }

  Log::Info("UnregisterUpdateSubsystem: '{}' (ID={})", it->second.name, id);
  m_SubsystemEntries.erase(it);
}

void Application::MarkSubsystemDirty(uint32 id) {
  auto it = m_SubsystemEntries.find(id);
  if (it != m_SubsystemEntries.end()) {
    it->second.eventPending = true;
  }
}

// ============================================================
// 混合驱动调度器 — 按阶段并行 + 子系统独立策略
//
// 调度策略：
//   1. 按 SubsystemExecPhase 分阶段串行（PrePhysics → Physics
//      → PostPhysics → LateUpdate）
//   2. 同一阶段内的所有子系统通过 JobSystem 并行执行
//   3. 每个子系统内部的 UpdateMode（Fixed/Throttled 等）各自独立
//   4. 第一阶段开始前、最后阶段结束后各有一个全局同步点
// ============================================================

void Application::DispatchSubsystemUpdates(float32 dt) {
  PROFILE_ZONE();
  auto* js = JobSystem::Get();
  bool isActive = true;
  if (m_LoopMode == LoopMode::Adaptive && !m_Headless && m_Window) {
    isActive = m_Window->IsActive() && !m_Window->IsMinimized();
  }

  // ── 重入防护 ──
  if (m_InsideDispatch) return;
  m_InsideDispatch = true;

  // ── 按执行阶段分组 ──
  // 收集每个阶段需要更新的子系统
  using PhaseGroup = std::vector<uint32>;
  std::array<PhaseGroup, static_cast<size_t>(SubsystemExecPhase::COUNT)> phaseGroups;

  for (auto& [id, entry] : m_SubsystemEntries) {
    const auto& config = entry.config;

    // ── 后台模式过滤 ──
    if (!isActive && !config.runInBackground) {
      continue;
    }

    // ── EventDriven 过滤 ──
    if (config.updateMode == SubsystemUpdateMode::EventDriven && !entry.eventPending) {
      continue;
    }

    // ── Manual 跳过 ──
    if (config.updateMode == SubsystemUpdateMode::Manual) {
      continue;
    }

    // ── Throttled 限频判断 ──
    if (config.updateMode == SubsystemUpdateMode::Throttled) {
      entry.timeSinceLast += dt;
      float32 minInterval = 1.0f / config.maxHz;
      if (entry.timeSinceLast < minInterval) {
        continue;  // 未达到更新间隔
      }
      // 到达更新点，重置计时器（实际 dt 传递累计值）
    }

    uint8 phaseIdx = static_cast<uint8>(config.execPhase);
    if (phaseIdx < phaseGroups.size()) {
      phaseGroups[phaseIdx].push_back(id);
    }
  }

  // ── 按阶段顺序串行执行，每阶段内子系统并行 ──
  for (size_t phase = 0; phase < phaseGroups.size(); ++phase) {
    const auto& group = phaseGroups[phase];
    if (group.empty()) continue;

    // 同一阶段的子系统并行调度
    for (uint32 id : group) {
      auto it = m_SubsystemEntries.find(id);
      if (it == m_SubsystemEntries.end()) continue;

      auto& entry = it->second;
      const auto& config = entry.config;

      // 安全：值捕获 updateFn / config / 指针，避免在 Job 执行期间
      // 因 map 被修改而导致引用悬挂。
      auto* entryPtr   = &entry;
      auto  updateFn   = entry.updateFn;
      auto  updateMode = config.updateMode;
      auto  fixedDt    = config.fixedDt;

      auto jobFn = [entryPtr, updateFn, updateMode, fixedDt, dt]() {
        float32 actualDt = dt;

        switch (updateMode) {
          case SubsystemUpdateMode::Default:
          case SubsystemUpdateMode::Variable: {
            if (updateFn) updateFn(actualDt);
            break;
          }
          case SubsystemUpdateMode::Fixed: {
            entryPtr->accumulator += actualDt;
            while (entryPtr->accumulator >= fixedDt) {
              if (updateFn) updateFn(fixedDt);
              entryPtr->accumulator -= fixedDt;
            }
            break;
          }
          case SubsystemUpdateMode::Throttled: {
            if (updateFn) updateFn(entryPtr->timeSinceLast);
            entryPtr->timeSinceLast = 0.0f;
            break;
          }
          case SubsystemUpdateMode::EventDriven: {
            if (updateFn) updateFn(actualDt);
            entryPtr->eventPending = false;
            break;
          }
          default: break;
        }
      };

      // 通过 JobSystem 调度
      if (js && js->GetThreadCount() > 0) {
        JobFunc wrappedFn = [jobFn](uint32) { jobFn(); };
        JobHandle h = js->Schedule(std::move(wrappedFn));
        entry.currentJobId = h.id;
      } else {
        jobFn();
        entry.currentJobId = 0;
      }
    }

    // ── 等待此阶段所有并行 Job 完成 ──
    // 完成后，worker 线程对 entry 中 accumulator / timeSinceLast /
    // eventPending 的写入已通过 JobSystem 的 release-acquire 链对主线程可见。
    if (js && js->GetThreadCount() > 0) {
      for (uint32 id : group) {
        auto it = m_SubsystemEntries.find(id);
        if (it == m_SubsystemEntries.end()) continue;
        if (it->second.currentJobId != 0) {
          js->Wait(JobHandle{it->second.currentJobId});
          it->second.currentJobId = 0;
        }
      }
    }
  }

  m_InsideDispatch = false;
}

void Application::InternalUpdate(float32 dt) {
  PROFILE_ZONE();
  // Audio upkeep (device health + deferred-release drain + one-shot
  // reclaim) runs even while the simulation is paused, hence before the
  // pause early-out below. InternalUpdate only runs on the subsystem-init
  // thread, which is the audio engine's owner thread.
  if (ProductionAudioReady()) {
    (void)m_AudioEngine->Update();
    Audio::UpdateOneShots(*m_AudioEngine);
  }
  IInput* rawInput = Input::Get();

  bool consoleCaptures = false;
  if (s_ConsolePanel) {
    // 使用直接的 Input 查询（绕过 s_BlockKeyboard，因为控制台切换必须始终响应）
    if (rawInput && rawInput->IsKeyPressed(KeyCode::GraveAccent)) {
      s_ConsolePanel->ToggleVisibility();
    }

    // 控制台激活时阻止游戏输入
    consoleCaptures = s_ConsolePanel->IsCapturingInput();
    Input::SetBlockInput(consoleCaptures, consoleCaptures);
  }

  // 菜单切换键使用物理边沿，忽略 GLFW_REPEAT；导航键仍允许 repeat。
  const bool escapeDown = rawInput && rawInput->IsKeyDown(KeyCode::Escape);
  const bool enterDown = rawInput && rawInput->IsKeyDown(KeyCode::Enter);
  const bool spaceDown = rawInput && rawInput->IsKeyDown(KeyCode::Space);
  const bool escapeEdge = escapeDown && !m_MenuEscapeDown;
  const bool enterEdge = enterDown && !m_MenuEnterDown;
  const bool spaceEdge = spaceDown && !m_MenuSpaceDown;
  m_MenuEscapeDown = escapeDown;
  m_MenuEnterDown = enterDown;
  m_MenuSpaceDown = spaceDown;

  // ── 阶段 0：菜单优先处理输入，避免同一按键同时驱动游戏与菜单 ──
  // 菜单通过原始 IInput 读取按键，从而不受下面为游戏设置的菜单独占标志影响。
  bool menuInteractive = false;
  bool menuInteractiveAtStart = false;
  if (m_IsPlaying) {
    menuInteractiveAtStart = m_MenuManager.IsInteractiveMenuOpen();
    const bool menuOpen =
        m_MenuManager.IsVisible() &&
        m_MenuManager.GetPage() != MenuManager::Page::None;

    if (!consoleCaptures && rawInput) {
      if (!menuOpen) {
        if (escapeEdge) {
          m_MenuManager.Open(MenuManager::Page::Pause);
        }
      } else {
        if (rawInput->IsKeyPressed(KeyCode::Up))    m_MenuManager.OnKeyPressed(KeyCode::Up);
        if (rawInput->IsKeyPressed(KeyCode::Down))  m_MenuManager.OnKeyPressed(KeyCode::Down);
        if (rawInput->IsKeyPressed(KeyCode::Left))  m_MenuManager.OnKeyPressed(KeyCode::Left);
        if (rawInput->IsKeyPressed(KeyCode::Right)) m_MenuManager.OnKeyPressed(KeyCode::Right);
        if (rawInput->IsKeyPressed(KeyCode::W))     m_MenuManager.OnKeyPressed(KeyCode::W);
        if (rawInput->IsKeyPressed(KeyCode::S))     m_MenuManager.OnKeyPressed(KeyCode::S);
        if (escapeEdge)                             m_MenuManager.OnKeyPressed(KeyCode::Escape);
        if (enterEdge)                              m_MenuManager.OnKeyPressed(KeyCode::Enter);
        if (spaceEdge)                              m_MenuManager.OnKeyPressed(KeyCode::Space);
      }
    }

    m_PauseController.SetReason(PauseReason::Console, consoleCaptures);
    m_PauseController.SetReason(PauseReason::Menu, m_MenuManager.IsGameplayPaused());
    m_PauseController.SetReason(
        PauseReason::TimeScale, Time::GetTimeScale() <= 0.0f);
    m_MenuManager.OnUpdate(dt);

    // 交互菜单打开的整帧都冻结游戏输入；从 GameUI 按 ESC 打开暂停的那一帧
    // 同样冻结，避免同一次按键先开菜单再触发游戏逻辑。
    menuInteractive =
        menuInteractiveAtStart || m_MenuManager.IsInteractiveMenuOpen();
  } else {
    m_PauseController.ClearAll();
  }

  Input::SetMenuBlockInput(menuInteractive && !consoleCaptures,
                           menuInteractive && !consoleCaptures);

  // 暂停时冻结模拟与子系统，但渲染、UI 与菜单输入继续。
  if (IsSimulationPaused()) return;

  // ── 阶段 A：引擎级输入处理（串行） ──
  // 注意：如果控制台或交互菜单激活，Input::IsKeyDown 等会返回 false
  if (Input::IsKeyDown(KeyCode::W)) {
    // m_Camera->MoveForward(dt);
  }
  if (Input::IsKeyDown(KeyCode::A)) {
    // m_Camera->MoveLeft(dt);
  }

  float32 dx = Input::GetMouseDeltaX();
  float32 dy = Input::GetMouseDeltaY();
  // m_Camera->Rotate(dx, dy);

  // ── 阶段 B：子类扩展 ──
  // 游戏运行时使用受 TimeScale 影响的 dt；编辑模式保持真实 dt。
  // 传入的 dt 可能是 Fixed 模式的固定步长，因此乘 scale 而不是直接取
  // Time::GetGameDeltaTime()，避免固定步长被真实帧间隔替换。
  const float32 simDt = m_IsPlaying ? dt * Time::GetTimeScale() : dt;
  OnUpdate(simDt);

  // ── 阶段 C：混合驱动调度 ──
  // 所有通过 RegisterUpdateSubsystem 注册的子系统按各自配置更新
  // 内部会利用 JobSystem::ParallelFor 对可并行的任务进行调度
  DispatchSubsystemUpdates(simDt);

  // 注意：不在此处额外调用 WaitAll()。
  // DispatchSubsystemUpdates 已按阶段逐一等待完成，此处的显式同步是多余的，
  // 且在主线程 work-stealing 场景下可能导致不可预期的执行顺序。
}
void Application::InitViewportFBO() {
  auto* oglCtx = static_cast<OpenGLContext*>(m_Window->GetContext());
  if (!oglCtx) return;

  m_GL = &oglCtx->GetGL();

  // ── 性能优化：惰性分配 Application 的 FBO ──
  // EditorDemo 设置了 m_RenderDefaultQuad = false，完全不使用此 FBO
  // 仅在旧模式（m_RenderDefaultQuad = true）时才实际分配显存
  if (m_RenderDefaultQuad) {
    m_ViewportFBO = std::make_unique<OpenGLFramebuffer>(*m_GL);
    m_ViewportFBO->Resize(800, 600);
  }

  // ViewportPanel 现在自管理 MRT FBO，只需传递上下文和 GL 库指针
  m_ViewportPanel.SetRenderContext(m_Window->GetContext());
  m_ViewportPanel.SetGLContext(m_GL);
}

void Application::ResizeViewportFBO(int w, int h) {
  // ── 性能优化：惰性 resize，仅当 FBO 已分配时才重设 ──
  if (m_ViewportFBO) {
    m_ViewportFBO->Resize(static_cast<uint32>(w), static_cast<uint32>(h));
    m_EditorCamera.SetViewportSize(static_cast<float32>(w),
                                   static_cast<float32>(h));
  }
  // 将视口尺寸传递到 ViewportPanel 的 MRT FBO
  // ViewportPanel 内部已自管理 m_Width/m_Height 和 FBO 重建
}

void Application::InternalRender() {
  PROFILE_ZONE();
  if (m_Headless) return;

  // ── 性能优化：当 EngineEditor 接管渲染时跳过 Application 的冗余 FBO ──
  // ViewportPanel 已自管理 MRT FBO，所有场景渲染在 Render3DScene 中完成
  // 此处仅保留 OnRender() 供子类扩展，跳过 FBO 绑定/清除/ResetPipelineState
  // 以消除 ∼15-20ms 的 GPU 管线刷新开销

  auto* oglCtx = static_cast<OpenGLContext*>(m_Window->GetContext());
  if (!oglCtx) return;

  // ── 仅当启用默认四边形的旧模式时才绑定 Application 的 FBO ──
  if (m_RenderDefaultQuad) {
    if (m_ViewportFBO && m_ViewportFBO->IsValid()) {
      m_ViewportFBO->Bind();
    }

    GladGLContext& gl = oglCtx->GetGL();
    gl.ClearColor(0.2f, 0.2f, 0.2f, 1.0f);
    gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    gl.Enable(GL_DEPTH_TEST);

    if (m_Shader && m_VAO && m_Texture) {
      m_Shader->Bind();
      oglCtx->BindViewModeUniform(m_Shader.get());
      m_Shader->SetMat4("u_ViewProjection",
                        m_EditorCamera.GetViewProjectionMatrixPtr());
      m_Texture->Bind(0);
      m_VAO->Bind();
      oglCtx->DrawIndexed(m_VAO);
    }

    if (m_ViewportFBO && m_ViewportFBO->IsValid()) {
      m_ViewportFBO->Unbind();
    }
    oglCtx->ResetPipelineState();
  }

  // ── 子类扩展渲染（EditorDemo 中为空，不产生任何开销） ──
  OnRender();
}

// ================================================================
// HRC-3 P1（V1-a）：production scene render
//
// 目的：让 headless / production 路径**真的把场景画出来**，而不是只清屏 + 读一个探针像素。
// 所有权：渲染能力属于 Application（engine 侧），EngineHost 只负责编排（在既有 frame 内调用）。
// 明确边界（docs/Editor-Avalonia-HRC3-P1P2-Contract.md P1-H1~H7）：
//   - 不调用 ViewportPanel::OnUpdate，不依赖 legacy ViewportPanel / EngineEditor；
//   - 不引入 tick 源（由调用方在既有 frame 里驱动）；
//   - 不画 m_RenderDefaultQuad 之类的合成图案，只画 session 场景的真实 renderable；
//   - 没有可渲染内容 ⇒ 返回 false（**不允许 clear-only 成功**）；
//   - 任何失败 ⇒ 返回 false，由调用方转成 typed failure。
// ================================================================

bool Application::InitProductionRenderResources(IRenderContext &context) {
  if (m_ProductionRenderReady) {
    return true;
  }
  if (!m_Headless) {
    // v1 只服务 headless/production 路径；窗口化路径继续走既有 InternalRender()。
    return false;
  }

  // ── HRC-3 D3：production pick pass 必须拿到 GL context ──
  //
  // m_GL 此前**只**在 InitViewportFBO() 里赋值，而那条路径依赖非 headless 的
  // m_Window。EngineHost 用的是 headless Application（无窗口），因此 m_GL 会是
  // nullptr —— 结果 pick pass 静默跳过：不报错、也不写任何 ID。
  // 那种「看起来正常、其实什么都没做」的失败正是 D3-C1 要排除的，
  // 所以这里从传入的 render context 显式解析，而不是依赖窗口路径的副作用。
  if (auto *oglCtx = dynamic_cast<OpenGLContext *>(&context)) {
    m_GL = &oglCtx->GetGL();
  }
  if (!m_GL) {
    Log::Error("[HRC-3 D3] production render context is not an OpenGLContext; "
               "pick pass cannot run (it will NOT silently no-op)");
  }

  // sprite_batch.{vert,frag} 与 OpenGLSpriteBatch 的顶点布局一致
  // （location 0 = vec2 pos，1 = vec2 uv，2 = vec4 color）。刻意不用
  // vertex.glsl/fragment.glsl —— 那是 default-quad 的着色器，布局不匹配。
  m_ProductionSpriteShader = m_Factory.CreateShader(
      "assets/shaders/sprite_batch.vert", "assets/shaders/sprite_batch.frag");
  // HRC-3 P1（P1-H7）：`CreateShader` 只会返回**非空**包装对象，即使编译/链接失败
  // （`OpenGLShader` 在源文件读不到时只是 `SetState(Failed)` 且**不打印任何日志**）。
  // 因此必须显式检查资源状态，否则"着色器没建成"会退化成"渲染了但没有内容"。
  if (!m_ProductionSpriteShader) {
    Log::Error("[HRC-3 P1] sprite_batch shader object is null");
    return false;
  }
  if (m_ProductionSpriteShader->IsFailed() || !m_ProductionSpriteShader->IsLoaded()) {
    Log::Error("[HRC-3 P1] sprite_batch shader failed to build "
               "(vert=assets/shaders/sprite_batch.vert frag=assets/shaders/sprite_batch.frag)");
    m_ProductionSpriteShader.reset();
    return false;
  }

  m_ProductionSceneRenderer =
      std::make_shared<SceneRenderer>(m_Factory, m_TextureManager);
  m_ProductionSceneRenderer->SetRenderContext(context);
  m_ProductionSceneRenderer->SetShader(m_ProductionSpriteShader);
  m_ProductionCamera = std::make_unique<OrthographicCamera>(-1.0f, 1.0f, -1.0f, 1.0f);
  m_ProductionSceneRenderer->SetCamera(m_ProductionCamera.get());

  // ── HRC-3 D3：production pick pass 资源 ──
  // 专用 pick shader（U3）：只声明 location=1 的 int 输出，不与 deferred/normal
  // shader 共用 fragment-output contract（deferred_geom.frag 也占 location=1）。
  m_ProductionPickShader = m_Factory.CreateShader(
      "assets/shaders/pick.vert", "assets/shaders/pick.frag");
  if (!m_ProductionPickShader ||
      m_ProductionPickShader->IsFailed() || !m_ProductionPickShader->IsLoaded()) {
    // 刻意 **不** 让 pick 资源失败拖垮 color pass：P1 的颜色证据必须不受 D3 影响。
    // 但必须显式记录，否则会退化成"看起来正常、其实没写 ID"的静默失败。
    Log::Error("[HRC-3 D3] pick shader failed to build "
               "(vert=assets/shaders/pick.vert frag=assets/shaders/pick.frag)");
    m_ProductionPickShader.reset();
    m_ProductionPickReady = false;
  } else {
    m_ProductionPickSceneRenderer =
        std::make_shared<SceneRenderer>(m_Factory, m_TextureManager);
    m_ProductionPickSceneRenderer->SetRenderContext(context);
    m_ProductionPickSceneRenderer->SetShader(m_ProductionPickShader);
    // 共用**同一个** camera 指针：两个 pass 的 u_ViewProjection 必须完全一致。
    m_ProductionPickSceneRenderer->SetCamera(m_ProductionCamera.get());
    m_ProductionPickReady = true;
    Log::Info("[HRC-3 D3] production pick pass resources ready");
  }

  m_ProductionRenderReady = true;
  Log::Info("[HRC-3 P1] production sprite-batch render resources ready");
  return true;
}

bool Application::RenderProductionFrame(IRenderContext &context, Scene &scene,
                                        uint32_t targetWidth, uint32_t targetHeight) {
  m_ProductionRenderableCount = 0;

  if (!m_ProductionRenderReady && !InitProductionRenderResources(context)) {
    return false;   // typed failure：shader / sprite batch 创建失败
  }
  if (targetWidth == 0 || targetHeight == 0) {
    return false;
  }

  // ── 1. 收集真实 renderable，并按其世界坐标框定相机 ──
  // 相机必须覆盖 sprite 的世界坐标（SpriteComponent 的 x/y 来自 world matrix 平移），
  // 否则 quad 会落在视锥外，产出"看起来渲染了但整帧只有背景色"的假象。
  //
  // 用**自己的** RenderQueue 做统计/包围盒：SceneRenderer::GetRenderQueue() 返回
  // const 引用，且 Render() 内部会自己 Clear + Collect，这里不碰它的队列。
  // VP3: every pick request starts from a clean Object-ID attachment so a
  // skipped 2D/3D pass can never return an ID from an older frame. This runs
  // before the no-2D-commands early return so mesh-only scenes are covered.
  if (m_ProductionPickPassEnabled && m_GL) {
    const GLint kNoHitSentinel = -1;
    const GLenum pickBuffers[2] = {GL_NONE, GL_COLOR_ATTACHMENT1};
    const GLenum colorBuffers[2] = {GL_COLOR_ATTACHMENT0, GL_NONE};
    m_GL->DrawBuffers(2, pickBuffers);
    m_GL->ClearBufferiv(GL_COLOR, 1, const_cast<GLint*>(&kNoHitSentinel));
    m_GL->DrawBuffers(2, colorBuffers);
    // The Object-ID attachment changed this frame, so the R8 selection mask
    // that mirrors it is stale.
    m_ProductionSelectionMaskDirty = true;
  }
  RenderQueue probeQueue;
  scene.CollectRenderCommands(probeQueue);
  const auto &commands = probeQueue.GetCommands();
  if (commands.empty()) {
    // 「没有可渲染内容」**不是**运行时失败：运行态（例如 play 期间编辑场景被换出）下
    // 编辑场景可能合法地没有 renderable。把这种情况做成 frame 失败会破坏 HRC-2 冻结的
    // pump/frame 契约（曾经把 RuntimeSeamProofThreeCycles 打成 PumpOneFrame=-1）。
    //
    // 因此语义分层：
    //   - 生产：没有内容 ⇒ 什么都不画，返回成功，renderable 计数为 0；
    //   - 证据：gate 用 renderables > 0 作为前置断言，前置不成立就报
    //     "insufficient scene content"，绝不把 clear-only 帧当成通过（P1-H5）。
    m_ProductionRenderableCount = 0;
    return true;
  }

  float minX = 0.0f, maxX = 0.0f, minY = 0.0f, maxY = 0.0f;
  for (size_t i = 0; i < commands.size(); ++i) {
    const auto &cmd = commands[i];
    const float x = cmd.worldMatrix[12];
    const float y = cmd.worldMatrix[13];
    const float halfSpriteW = 0.5f * std::sqrt(cmd.worldMatrix[0] * cmd.worldMatrix[0] +
                                                cmd.worldMatrix[1] * cmd.worldMatrix[1] +
                                                cmd.worldMatrix[2] * cmd.worldMatrix[2]);
    const float halfSpriteH = 0.5f * std::sqrt(cmd.worldMatrix[4] * cmd.worldMatrix[4] +
                                                cmd.worldMatrix[5] * cmd.worldMatrix[5] +
                                                cmd.worldMatrix[6] * cmd.worldMatrix[6]);
    if (i == 0) {
      minX = x - halfSpriteW; maxX = x + halfSpriteW;
      minY = y - halfSpriteH; maxY = y + halfSpriteH;
    } else {
      minX = std::min(minX, x - halfSpriteW); maxX = std::max(maxX, x + halfSpriteW);
      minY = std::min(minY, y - halfSpriteH); maxY = std::max(maxY, y + halfSpriteH);
    }
  }

  const float aspect = static_cast<float>(targetWidth) / static_cast<float>(targetHeight);
  const float cx = 0.5f * (minX + maxX);
  const float cy = 0.5f * (minY + maxY);
  float halfViewW = std::max(0.5f * (maxX - minX), 1.0f) * 1.10f;   // 10% 边距
  float halfViewH = std::max(0.5f * (maxY - minY), 1.0f) * 1.10f;
  // 保持目标宽高比：不足的一侧补齐，避免拉伸变形。
  if (halfViewW / halfViewH < aspect) halfViewW = halfViewH * aspect;
  else                               halfViewH = halfViewW / aspect;
  m_ProductionCamera = std::make_unique<OrthographicCamera>(
      cx - halfViewW, cx + halfViewW, cy - halfViewH, cy + halfViewH);
  m_ProductionSceneRenderer->SetCamera(m_ProductionCamera.get());

  // ── 2. 画进调用方已绑定的 framebuffer ──
  m_ProductionSpriteShader->Bind();
  // ISpriteBatch 需要绑定到 texture unit 0；其余按注释设置 uniform 数量 0，避免行数漂移
  m_ProductionSpriteShader->SetInt("u_Texture", 0);
  m_ProductionSceneRenderer->Render(scene);

  m_ProductionRenderableCount = static_cast<uint32_t>(commands.size());

  // ── HRC-3 D3：production pick pass（同一帧、同一批 command、同一 camera）──
  //
  // D3-C1：pick 真值必须是**当前** production frame 的 ID 表面，因此本 pass
  // 与上面的 color pass 在同一次 RenderProductionFrame 内完成，而不是"事后"
  // 对某个残留 buffer 采样（D3-C4 禁止"最近一次 pick buffer"语义）。
  //
  // 刻意复用 commands / ToSpriteData / camera / 同一个 sprite batch 实现：
  // 只要这里自己重算一份几何，ID 就会与颜色错位且**不会报错**。
  m_ProductionPickEntityCount = 0;
  // D3-C1/U2：pick pass 只在**显式启用**时运行，默认关闭。
  //
  // 关闭的理由是 contract，而不是任何挂起：U2 冻结的语义是「pick-ID pass **仅当存在
  // pending request** 时运行」，而当前**尚无 request channel**（那属于 D3 ABI
  // mini-contract）。没有请求却每帧跑 ID pass 纯属浪费。
  //
  // 注：D3-H1 已证明 pick pass 本身**不存在**已证实的 hang —— 连续三帧 P0..P8 全部
  // 完整执行。之前那次"挂起"来自 stale EditorBridge.dll，与 pick pass 无关。
  const bool m_ProductionPickEnabledForThisFrame = m_ProductionPickPassEnabled;
  if (m_ProductionPickEnabledForThisFrame && m_ProductionPickReady && m_GL &&
      m_ProductionPickSceneRenderer) {
    auto pickBatch = m_ProductionPickSceneRenderer->GetSpriteBatch();
    if (pickBatch) {

      // D3-C2：attachment 1 显式清成 sentinel **-1**。
      // 绝不能用普通 glClear —— 那会清成 0，而 0 是 reserved/invalid，
      // 未命中就会被读成假命中（false hit）。
      const GLint kNoHitSentinel = -1;
      const GLenum pickDrawBuffers[2] = {GL_NONE, GL_COLOR_ATTACHMENT1};
      const GLenum colorDrawBuffers[2] = {GL_COLOR_ATTACHMENT0, GL_NONE};
      m_GL->DrawBuffers(2, pickDrawBuffers);
      m_GL->ClearBufferiv(GL_COLOR, 1,
                          const_cast<GLint*>(&kNoHitSentinel));
      m_GL->Clear(GL_DEPTH_BUFFER_BIT);

      m_ProductionPickShader->Bind();
      m_ProductionPickShader->SetMat4(
          "u_ViewProjection",
          m_ProductionCamera->GetViewProjectionMatrixPtr());
      m_ProductionPickShader->SetInt("u_Texture", 0);

      // 逐 entity 提交：u_EntityID 是 per-draw uniform，所以每个 command
      // Draw + Flush 一次，保证 ID 与像素一一对应。
      std::shared_ptr<Texture> currentTexture;
      bool began = false;
      for (const auto &cmd : commands) {
        auto tex = cmd.texture;
        if (!tex) {
          continue;   // 与 color pass 相同的跳过规则，保持两 pass 像素一致
        }
        if (began && tex != currentTexture) {
          pickBatch->End();
          began = false;
        }
        if (!began) {
          currentTexture = tex;
          pickBatch->Begin(currentTexture);
          began = true;
        }
        if (cmd.entityId == 0) {
          // 0 = 未填充/无 owner。绝不写入 0（reserved），写 -1 保持 no-hit 语义。
          m_ProductionPickShader->SetInt("u_EntityID", kNoHitSentinel);
        } else {
          m_ProductionPickShader->SetInt(
              "u_EntityID", static_cast<int>(cmd.entityId));
        }
        SpriteData pickData;
        m_ProductionSceneRenderer->ToSpriteData(cmd, pickData);
        pickBatch->Draw(pickData);
        pickBatch->Flush();
        m_ProductionPickEntityCount += 1;
      }
      if (began) {
        pickBatch->End();
      }

      // 恢复 color attachment 为唯一输出，避免污染后续 pass。
      m_GL->DrawBuffers(2, colorDrawBuffers);
    }
  }

  return true;
}

bool Application::InitProduction3DRenderResources(IRenderContext &context) {
  if (m_Production3DRenderReady) {
    return true;
  }
  if (!m_Headless) {
    return false;
  }

  if (auto *oglCtx = dynamic_cast<OpenGLContext *>(&context)) {
    m_GL = &oglCtx->GetGL();
  }
  if (!m_GL) {
    Log::Error("[P4-B C2] production 3D render context is not an OpenGLContext");
    return false;
  }

  // 3D shader (3d_lit.vert/frag)
  m_Production3DShader = m_Factory.CreateShader(
      "assets/shaders/3d_lit.vert", "assets/shaders/3d_lit.frag");
  if (!m_Production3DShader || m_Production3DShader->IsFailed() ||
      !m_Production3DShader->IsLoaded()) {
    Log::Error("[P4-B C2] 3d_lit shader failed to build");
    m_Production3DShader.reset();
    return false;
  }

  // MeshRenderer
  m_Production3DMeshRenderer =
      std::make_shared<MeshRenderer>(m_Factory, context);
  m_Production3DMeshRenderer->SetShader(m_Production3DShader);
  m_Production3DMeshRenderer->SetExposure(m_ProductionExposure);
  // VP3: 3D mesh Object-ID pass shader (writes attachment 1 only).
  m_ProductionMeshPickShader = m_Factory.CreateShader(
      "assets/shaders/mesh_pick.vert", "assets/shaders/pick.frag");
  m_ProductionMeshPickReady =
      m_ProductionMeshPickShader && !m_ProductionMeshPickShader->IsFailed() &&
      m_ProductionMeshPickShader->IsLoaded();
  if (!m_ProductionMeshPickReady) {
    Log::Error("[VP3] mesh pick shader failed to build");
    m_ProductionMeshPickShader.reset();
  }
  // VP3-C: screen-space Object-ID highlight shader + fullscreen-triangle VAO.
  m_ProductionHoverHighlightShader = m_Factory.CreateShader(
      "assets/shaders/object_id_highlight.vert",
      "assets/shaders/object_id_highlight.frag");
  if (!m_ProductionHoverHighlightShader ||
      m_ProductionHoverHighlightShader->IsFailed() ||
      !m_ProductionHoverHighlightShader->IsLoaded()) {
    Log::Warn("[VP3-C] hover highlight shader failed to build; hover visual disabled");
    m_ProductionHoverHighlightShader.reset();
  } else if (m_GL && m_HoverHighlightVao == 0) {
    m_GL->GenVertexArrays(1, &m_HoverHighlightVao);
  }
  // The mask pass shares the fullscreen-triangle VAO and the same sorted
  // selection SSBO as the outline shader.
  m_ProductionSelectionMaskShader = m_Factory.CreateShader(
      "assets/shaders/object_id_highlight.vert",
      "assets/shaders/selection_mask.frag");
  if (!m_ProductionSelectionMaskShader ||
      m_ProductionSelectionMaskShader->IsFailed() ||
      !m_ProductionSelectionMaskShader->IsLoaded()) {
    Log::Warn("[VP3-D] selection mask shader failed to build; "
              "outline keeps the fragment-side id search");
    m_ProductionSelectionMaskShader.reset();
  }

  // P8-G9: procedural viewport backdrop (gradient + infinite grid).
  m_ViewportGridShader = m_Factory.CreateShader(
      "assets/shaders/object_id_highlight.vert",
      "assets/shaders/viewport_grid.frag");
  m_ViewportGridShaderReady =
      m_ViewportGridShader && !m_ViewportGridShader->IsFailed() &&
      m_ViewportGridShader->IsLoaded();
  if (!m_ViewportGridShaderReady) {
    Log::Warn("[P8-G9] viewport grid shader failed to build; using clear color");
    m_ViewportGridShader.reset();
  } else {
    if (m_GL && m_ViewportGridVao == 0)
      m_GL->GenVertexArrays(1, &m_ViewportGridVao);
    Log::Info("[P8-G9] procedural viewport backdrop ready");
  }

  // Screen-space Cavity/AO post-process. Both passes reuse the attribute-less
  // fullscreen-triangle vertex shader used by the grid / hover overlay.
  m_ProductionCavityShader = m_Factory.CreateShader(
      "assets/shaders/object_id_highlight.vert",
      "assets/shaders/cavity.frag");
  m_ProductionAOCompositeShader = m_Factory.CreateShader(
      "assets/shaders/object_id_highlight.vert",
      "assets/shaders/ao_composite.frag");
  const bool cavityShaderOk =
      m_ProductionCavityShader && !m_ProductionCavityShader->IsFailed() &&
      m_ProductionCavityShader->IsLoaded();
  const bool compositeShaderOk =
      m_ProductionAOCompositeShader && !m_ProductionAOCompositeShader->IsFailed() &&
      m_ProductionAOCompositeShader->IsLoaded();
  m_ProductionAOPostReady = cavityShaderOk && compositeShaderOk;
  m_ProductionFxaaShader = m_Factory.CreateShader(
      "assets/shaders/object_id_highlight.vert",
      "assets/shaders/fxaa.frag");
  m_ProductionFxaaReady = m_ProductionFxaaShader &&
                          !m_ProductionFxaaShader->IsFailed() &&
                          m_ProductionFxaaShader->IsLoaded();
  if (m_ProductionFxaaReady) {
    Log::Info("[FXAA] fullscreen FXAA ready");
  } else {
    Log::Warn("[FXAA] shader failed to build; FXAA disabled");
    m_ProductionFxaaShader.reset();
  }
  // TAA resolve (9.282): the RHI twin post_taa.frag adapted to the
  // production fullscreen vertex layout (vUv).
  m_ProductionTaaShader = m_Factory.CreateShader(
      "assets/shaders/object_id_highlight.vert",
      "assets/shaders/taa_resolve.frag");
  m_ProductionTaaReady = m_ProductionTaaShader &&
                         !m_ProductionTaaShader->IsFailed() &&
                         m_ProductionTaaShader->IsLoaded();
  if (m_ProductionTaaReady) {
    Log::Info("[TAA] temporal resolve ready (r_taa on to enable)");
  } else {
    Log::Warn("[TAA] shader failed to build; TAA disabled");
    m_ProductionTaaShader.reset();
  }
  // Bloom chain (9.298): extract/down/up/composite share the fullscreen VS.
  {
    static const char* const kBloomFragments[4] = {
        "assets/shaders/post_bloom_extract.frag",
        "assets/shaders/post_bloom_down.frag",
        "assets/shaders/post_bloom_up.frag",
        "assets/shaders/post_bloom_composite.frag"};
    m_ProductionBloomReady = true;
    for (int i = 0; i < 4; ++i) {
      m_ProductionBloomShaders[i] = m_Factory.CreateShader(
          "assets/shaders/post_fullscreen.vert", kBloomFragments[i]);
      if (!m_ProductionBloomShaders[i] ||
          m_ProductionBloomShaders[i]->IsFailed() ||
          !m_ProductionBloomShaders[i]->IsLoaded()) {
        m_ProductionBloomReady = false;
        m_ProductionBloomShaders[i].reset();
      }
    }
    if (m_ProductionBloomReady) {
      Log::Info("[Bloom] production bloom ready (r_bloom on to enable)");
    } else {
      Log::Warn("[Bloom] shader build failed; bloom disabled");
    }
  }
  // Velocity pass for TAA (9.310).
  m_ProductionVelocityShader = m_Factory.CreateShader(
      "assets/shaders/velocity.vert", "assets/shaders/velocity.frag");
  m_ProductionVelocityReady = m_ProductionVelocityShader &&
                              !m_ProductionVelocityShader->IsFailed() &&
                              m_ProductionVelocityShader->IsLoaded();
  if (m_ProductionVelocityReady) {
    Log::Info("[TAA] velocity pass ready");
  } else {
    Log::Warn("[TAA] velocity shader failed to build; per-object velocity disabled");
    m_ProductionVelocityShader.reset();
  }
  if (m_ProductionAOPostReady) {
    if (m_GL && m_ProductionAOVao == 0)
      m_GL->GenVertexArrays(1, &m_ProductionAOVao);
    Log::Info("[VP-AO] screen-space cavity/AO post-process ready");
  } else {
    Log::Warn("[VP-AO] cavity/AO shaders failed to build; post-process disabled");
    m_ProductionCavityShader.reset();
    m_ProductionAOCompositeShader.reset();
  }

  m_Production3DMeshRenderer->SetAmbientColor(Vec3(0.30f, 0.30f, 0.40f));
  m_Production3DMeshRenderer->AddLight({Vec3(5.0f, 10.0f, 5.0f),
                                       Vec3(1.0f, 1.0f, 1.0f), 1.0f});

  // v1.50: probe atlas environment background shader. Without it a probe
  // capture only contains meshes over a black clear, so sampling along a
  // surface normal replaces the ambient/IBL term with black.
  m_ProbeEnvShader = m_Factory.CreateShader(
      "assets/shaders/post_fullscreen.vert", "assets/shaders/probe_env.frag");
  m_ProbeEnvReady = m_ProbeEnvShader && !m_ProbeEnvShader->IsFailed() &&
                    m_ProbeEnvShader->IsLoaded();
  if (m_ProbeEnvReady) {
    Log::Info("[LightProbe] environment capture background ready");
  } else {
    Log::Warn("[LightProbe] environment capture shader failed; probes keep black background");
    m_ProbeEnvShader.reset();
  }

  // Shadow mapping (ABI v1.53): 4-cascade CSM from the fixed production
  // light direction above. Off by default; the depth shader + GL mapper
  // must both come up or the state honestly reports invalid.
  {
    auto depthShader = m_Factory.CreateShader(
        "assets/shaders/depth_only.vert", "assets/shaders/depth_only.frag");
    if (m_GL && depthShader && !depthShader->IsFailed() &&
        depthShader->GetNativeHandle() != 0) {
      const Rendering::ShadowMapperConfig shadowConfig =
          BuildProductionShadowConfig();
      m_ProductionShadowMapper =
          std::make_unique<Rendering::GLShadowMapper>(*m_GL);
      if (m_ProductionShadowMapper->InitializeGL(shadowConfig)) {
        m_Production3DMeshRenderer->SetShadowMapper(
            m_ProductionShadowMapper.get());
        m_Production3DMeshRenderer->SetDepthShader(depthShader);
        m_Production3DMeshRenderer->SetShadowEnabled(
            m_ProductionShadowEnabled && ProductionShadowValid());
        Log::Info("[Shadow] depth mapper ready ({}, {} cascades)",
                  shadowConfig.shadowMapSize, shadowConfig.numCascades);
      } else {
        m_ProductionShadowMapper.reset();
        Log::Warn("[Shadow] depth mapper init failed; shadows unavailable");
      }
    } else {
      Log::Warn("[Shadow] depth shader unavailable; shadows unavailable");
    }
  }

  // E2.3: bake image-based lighting from a real Radiance HDR. Every failure
  // path (missing asset, non-GL backend, incomplete FBO) leaves m_IBL detached
  // so the shader keeps the honest single-ambient fallback.
  m_ProductionIBLBaker = std::make_shared<Rendering::IBLBaker>();
  m_ProductionIBLBaker->SetDrawCallSink(GetRenderContext());
  // A source chosen before the first production frame (v1.48) wins over the
  // committed default instead of being overwritten by initialization.
  const std::string environmentPath =
      m_ProductionIBLSourcePath.empty()
          ? "assets/environment/studio_small_09_1k.hdr"
          : m_ProductionIBLSourcePath;
  m_ProductionIBLSourcePath = environmentPath;
  if (m_ProductionIBLBaker->Initialize(m_Factory, environmentPath) &&
      m_ProductionIBLBaker->ComputeAll()) {
    m_ProductionIBLBaked = true;
    SetProductionIBLEnabled(m_ProductionIBLEnabled);
    Log::Info("[E2.3] IBL baked from {}", environmentPath);
  } else {
    m_ProductionIBLBaked = false;
    m_Production3DMeshRenderer->SetIBL(nullptr);
    Log::Warn("[E2.3] IBL unavailable; Shaded keeps its single ambient term");
  }

  // Default EditorCamera (external input mode, perspective)
  m_Production3DCamera = std::make_unique<EditorCamera>();
  m_Production3DCamera->SetExternalInputMode(true);
  m_Production3DCamera->SetViewportSize(800.0f, 600.0f);
  m_Production3DCamera->SetProjectionType(CameraProjectionType::Perspective);
  m_Production3DCamera->SetMouseSensitivity(m_CameraSensitivity);
  m_Production3DCamera->SetInvertY(m_CameraInvertY);
  m_Production3DCamera->SetDistance(10.0f);
  m_Production3DCamera->SetFocusPoint(Vec3(0.0f, 0.0f, 0.0f));
  m_Production3DCamera->OnUpdate(0.0f);
  // Feed matrices to MeshRenderer via raw matrices
  m_Production3DMeshRenderer->SetCameraMatrices(
      *reinterpret_cast<const Mat4 *>(m_Production3DCamera->GetViewMatrixPtr()),
      *reinterpret_cast<const Mat4 *>(m_Production3DCamera->GetProjectionMatrixPtr()),
      m_Production3DCamera->GetPosition());

  if (m_GL) {
    auto renderer = std::make_unique<Engine::Rendering::DebugDraw::OpenGL46DebugDrawRenderer>(
        *m_GL, &context);
    m_ProductionDebugDraw = std::make_unique<Engine::Rendering::DebugDraw::DebugDraw>();
    if (m_ProductionDebugDraw->Initialize(std::move(renderer)) !=
        Engine::Rendering::DebugDraw::Status::Ok) {
      Log::Error("[P4-B C5-1] DebugDraw initialize failed");
      m_ProductionDebugDraw.reset();
      m_ProductionDebugDrawReady = false;
    } else {
      m_ProductionDebugDrawReady = true;
      // Physics debug adapters (9.262 consolidation onto the T-5
      // DebugDraw adapters): buffered mode, replayed into the frame
      // window below. Created with the service so the reference the
      // adapters bind stays valid for the application lifetime.
      m_PhysicsDebugDraw2DAdapter =
          std::make_unique<Engine::Rendering::DebugDraw::PhysicsDebugDrawAdapter2D>(
              *m_ProductionDebugDraw);
      m_PhysicsDebugDraw2DAdapter->SetBuffered(true);
      m_PhysicsDebugDraw3DAdapter =
          std::make_unique<Engine::Rendering::DebugDraw::PhysicsDebugDrawAdapter3D>(
              *m_ProductionDebugDraw);
      m_PhysicsDebugDraw3DAdapter->SetBuffered(true);
    }
  }

  m_Production3DRenderReady = true;

  // P4-E Gate B: create GL46 device + queue + transient heap for RenderGraph.
  // Created lazily here (headless path already guarantees m_GL is valid).
  if (m_GL && !m_ProductionRenderGraphDevice) {
    auto glDevice = std::make_unique<Engine::RHI::GL46Device>();
    if (glDevice->InitializeWithGLContext(m_GL, 800, 600)) {
      glDevice->SetDrawCallSink(GetRenderContext());
      m_ProductionRenderGraphQueue =
          glDevice->GetQueue(Engine::RHI::QueueType::Graphics);
      m_ProductionRenderGraphDevice = std::move(glDevice);
    }
    m_ProductionTransientHeap = std::make_unique<Engine::Rendering::TransientHeap>();
    if (m_ProductionRenderGraphDevice) {
      m_ProductionTransientHeap->Initialize(*m_ProductionRenderGraphDevice);
    }
  }

  return true;
}

bool Application::ConfigureProductionParticles(
    const GPUParticleConfig& config) {
  if (!m_ProductionRenderGraphDevice) {
    Log::Warn("[Particles] production RHI device unavailable "
              "(headless or GL not initialized)");
    return false;
  }
  auto particles = std::make_unique<GPUParticleSystem>();
  if (!particles->Initialize(*m_ProductionRenderGraphDevice, config)) {
    Log::Warn("[Particles] failed to initialize production GPU particles");
    return false;
  }
  m_ProductionParticles = std::move(particles);
  m_ProductionParticlesEnabled = true;
  Log::Info("[Particles] production GPU particles configured ({} max)",
            config.maxParticles);
  return true;
}

bool Application::ProductionParticlesReady() const {
  return m_ProductionParticles && m_ProductionParticles->IsValid();
}

uint32_t Application::ProductionParticleActiveCount() const {
  return m_ProductionParticles ? m_ProductionParticles->GetActiveCount() : 0u;
}

void Application::SpawnProductionParticles(uint32_t count) {
  if (m_ProductionParticles && m_ProductionParticles->IsValid())
    m_ProductionParticles->Spawn(count);
}

void Application::RenderProductionParticles(const Mat4& viewProj,
                                            int32_t viewportX,
                                            int32_t viewportY,
                                            uint32_t viewportWidth,
                                            uint32_t viewportHeight) {
  if (!m_ProductionParticlesEnabled || !m_ProductionParticles ||
      !m_ProductionParticles->IsValid() || !m_GL || viewportWidth == 0 ||
      viewportHeight == 0)
    return;
  auto* gl = m_GL;
  // Isolate particle draw state (the GL46 command list binds its own PSO,
  // VAO, blend/depth/cull state) so post/overlay passes are unaffected.
  GLint savedFbo = 0;
  GLint savedViewport[4] = {0, 0, 0, 0};
  GLint savedProgram = 0;
  GLint savedVao = 0;
  GLint savedDepthFunc = 0;
  GLint savedDepthMask = GL_TRUE;
  GLint savedSrcRgb = GL_ONE, savedDstRgb = GL_ZERO;
  GLint savedSrcA = GL_ONE, savedDstA = GL_ZERO;
  GLint savedScissor[4] = {0, 0, 0, 0};
  GLint savedPolygon[2] = {GL_FILL, GL_FILL};
  GLboolean savedColorMask[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
  gl->GetIntegerv(GL_FRAMEBUFFER_BINDING, &savedFbo);
  gl->GetIntegerv(GL_VIEWPORT, savedViewport);
  gl->GetIntegerv(GL_CURRENT_PROGRAM, &savedProgram);
  gl->GetIntegerv(GL_VERTEX_ARRAY_BINDING, &savedVao);
  gl->GetIntegerv(GL_DEPTH_FUNC, &savedDepthFunc);
  gl->GetIntegerv(GL_DEPTH_WRITEMASK, &savedDepthMask);
  gl->GetIntegerv(GL_BLEND_SRC_RGB, &savedSrcRgb);
  gl->GetIntegerv(GL_BLEND_DST_RGB, &savedDstRgb);
  gl->GetIntegerv(GL_BLEND_SRC_ALPHA, &savedSrcA);
  gl->GetIntegerv(GL_BLEND_DST_ALPHA, &savedDstA);
  gl->GetIntegerv(GL_SCISSOR_BOX, savedScissor);
  gl->GetIntegerv(GL_POLYGON_MODE, savedPolygon);
  gl->GetBooleanv(GL_COLOR_WRITEMASK, savedColorMask);
  const GLboolean savedBlend = gl->IsEnabled(GL_BLEND);
  const GLboolean savedDepth = gl->IsEnabled(GL_DEPTH_TEST);
  const GLboolean savedCull = gl->IsEnabled(GL_CULL_FACE);
  const GLboolean savedScissorEnabled = gl->IsEnabled(GL_SCISSOR_TEST);

  gl->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionRenderTargetFbo);
  gl->Viewport(viewportX, viewportY, static_cast<GLsizei>(viewportWidth),
               static_cast<GLsizei>(viewportHeight));
  gl->Disable(GL_SCISSOR_TEST);
  m_ProductionParticles->Render(viewProj);

  gl->BindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(savedFbo));
  gl->Viewport(savedViewport[0], savedViewport[1], savedViewport[2],
               savedViewport[3]);
  gl->UseProgram(static_cast<GLuint>(savedProgram));
  gl->BindVertexArray(static_cast<GLuint>(savedVao));
  gl->DepthFunc(static_cast<GLenum>(savedDepthFunc));
  gl->DepthMask(savedDepthMask != 0 ? GL_TRUE : GL_FALSE);
  gl->BlendFuncSeparate(static_cast<GLenum>(savedSrcRgb),
                        static_cast<GLenum>(savedDstRgb),
                        static_cast<GLenum>(savedSrcA),
                        static_cast<GLenum>(savedDstA));
  gl->PolygonMode(GL_FRONT_AND_BACK, static_cast<GLenum>(savedPolygon[0]));
  gl->ColorMask(savedColorMask[0], savedColorMask[1], savedColorMask[2],
                savedColorMask[3]);
  gl->Scissor(savedScissor[0], savedScissor[1], savedScissor[2],
              savedScissor[3]);
  if (savedBlend) gl->Enable(GL_BLEND); else gl->Disable(GL_BLEND);
  if (savedDepth) gl->Enable(GL_DEPTH_TEST); else gl->Disable(GL_DEPTH_TEST);
  if (savedCull) gl->Enable(GL_CULL_FACE); else gl->Disable(GL_CULL_FACE);
  if (savedScissorEnabled) gl->Enable(GL_SCISSOR_TEST);
  else gl->Disable(GL_SCISSOR_TEST);
}

void Application::SetProductionSurfaceGeneration(uint64_t generation) {
  m_ProductionSurfaceGeneration = generation;
  if (m_ProductionRenderGraph) {
    m_ProductionRenderGraph->SetSurfaceIdentity(
        generation, m_ProductionRenderTargetFbo);
  }
}

bool Application::ProductionIBLActive() const {
  return m_Production3DMeshRenderer != nullptr &&
         m_Production3DMeshRenderer->HasIBL();
}

Rendering::ShadowMapperConfig
Application::BuildProductionShadowConfig() const {
  Rendering::ShadowMapperConfig shadowConfig;
  const EngineSettings::Graphics gfx = m_EngineSettings.GetGraphics();
  shadowConfig.shadowMapSize = static_cast<uint32_t>(
      std::max(256, std::min(gfx.shadowMapSize, 8192)));
  shadowConfig.numCascades = static_cast<uint32_t>(
      std::max(1, std::min(gfx.shadowCascades, 4)));
  // Cascades cover the configured view-depth range even if the
  // camera far plane is raised past it (resolution stays at gameplay
  // range); <=0 in settings means full far coverage.
  shadowConfig.shadowDistance =
      std::clamp(gfx.shadowDistance, 0.0f, 500.0f);
  shadowConfig.lightDir = Vec3::Normalize(Vec3(5.0f, 10.0f, 5.0f));
  shadowConfig.lightPos = Vec3(5.0f, 10.0f, 5.0f);
  return shadowConfig;
}

void Application::ApplyEngineSettings(bool reinitializeShadow) {
  const EngineSettings::Graphics gfx = m_EngineSettings.GetGraphics();
  m_VSyncEnabled = gfx.vsync;
  if (m_Window) m_Window->SetVSync(gfx.vsync);
  m_TargetFpsCap = std::clamp(gfx.targetFPS, 0, 1000);
  m_DrawCallLimit = std::clamp(gfx.drawCallLimit, 0, 100000);
  if (auto* context = GetRenderContext()) {
    context->SetDrawCallLimit(static_cast<uint32>(m_DrawCallLimit));
  }
  m_PostFxEnabled = gfx.enablePostFX;
  m_RenderScale = (std::isfinite(gfx.renderScale) && gfx.renderScale > 0.0f)
                      ? std::max(0.25f, std::min(gfx.renderScale, 2.0f))
                      : 1.0f;
  const float exposure = std::isfinite(gfx.exposure)
                             ? std::clamp(gfx.exposure, 0.05f, 16.0f)
                             : 1.0f;
  (void)SetProductionExposure(exposure);
  const EngineSettings::Audio audioSettings =
      SanitizeAudioSettings(m_EngineSettings.GetAudio());
  m_AudioPreMuteVolume = audioSettings.masterVolume;
  m_AudioMuted = audioSettings.muted;
  m_AudioMasterVolume = m_AudioMuted ? 0.0f : m_AudioPreMuteVolume;
  m_AudioMusicVolume = audioSettings.musicVolume;
  m_AudioSfxVolume = audioSettings.sfxVolume;
  m_AudioChannels = audioSettings.audioChannels;
  Audio::SetMaxActiveOneShots(m_AudioChannels);
  ApplyAudioSettingsToEngine();
  // Keep the in-game Settings page display aligned with the loaded config
  // without treating this sync as a user edit.
  m_SyncingMenuManager = true;
  if (std::abs(m_MenuManager.GetMasterVolume() - audioSettings.masterVolume) >
      1e-6f) {
    m_MenuManager.SetMasterVolume(audioSettings.masterVolume);
  }
  if (std::abs(m_MenuManager.GetSfxVolume() - audioSettings.sfxVolume) >
      1e-6f) {
    m_MenuManager.SetSfxVolume(audioSettings.sfxVolume);
  }
  // Fullscreen is authoritative for the live window and MenuManager on both
  // startup (reinitializeShadow=false) and settings reload.
  if (m_MenuManager.IsFullscreen() != gfx.fullscreen) {
    m_MenuManager.SetFullscreen(gfx.fullscreen);
  }
  m_SyncingMenuManager = false;
  ApplyFullscreenToWindow(gfx.fullscreen);
  if (reinitializeShadow) {
    // Preferences Save & Apply reloads this file; window size edits must take
    // effect on the live window instead of waiting for the next process
    // launch. Startup calls ApplyEngineSettings(false) and already created the
    // window with these dimensions.
    const int32 width = std::clamp(gfx.windowWidth, 320, 16384);
    const int32 height = std::clamp(gfx.windowHeight, 200, 16384);
    m_PendingWindowWidth = width;
    m_PendingWindowHeight = height;
    if (m_Window && !gfx.fullscreen) {
      m_Window->SetWindowSize(width, height);
    }
  }
  if (reinitializeShadow && m_GL && m_ProductionShadowMapper) {
    const Rendering::ShadowMapperConfig shadowConfig =
        BuildProductionShadowConfig();
    const Rendering::ShadowMapperConfig& current =
        m_ProductionShadowMapper->GetConfig();
    const bool shadowConfigChanged =
        !m_ProductionShadowMapper->IsValid() ||
        current.shadowMapSize != shadowConfig.shadowMapSize ||
        current.numCascades != shadowConfig.numCascades ||
        std::abs(current.shadowDistance - shadowConfig.shadowDistance) >
            1e-6f;
    // Only rebuild GPU shadow resources when their configuration actually
    // changed; unrelated settings reloads must not drop a valid mapper.
    if (shadowConfigChanged) {
      if (!m_ProductionShadowMapper->InitializeGL(shadowConfig)) {
        // Mapper object stays alive but invalid; the renderer already
        // gates all shadow use on IsValid(), so this degrades honestly.
        Log::Warn("[Shadow] settings reload: depth mapper re-init failed; "
                  "shadows unavailable");
      } else {
        Log::Info("[Shadow] depth mapper reloaded ({}, {} cascades)",
                  shadowConfig.shadowMapSize, shadowConfig.numCascades);
      }
    }
  }
}

EngineSettings::Audio Application::SanitizeAudioSettings(
    const EngineSettings::Audio& in) {
  const EngineSettings::Audio defaults;
  const auto volume = [](float32 v, float32 fallback) {
    return std::isfinite(v) ? std::clamp(v, 0.0f, 1.0f) : fallback;
  };
  EngineSettings::Audio out;
  out.masterVolume = volume(in.masterVolume, defaults.masterVolume);
  out.musicVolume = volume(in.musicVolume, defaults.musicVolume);
  out.sfxVolume = volume(in.sfxVolume, defaults.sfxVolume);
  out.audioChannels =
      in.audioChannels > 0 ? std::min(in.audioChannels, 512)
                           : defaults.audioChannels;
  out.muted = in.muted;
  return out;
}

bool Application::PlayProductionOneShot(AudioClip& clip, Audio::AudioBus bus,
                                        const Vec3& position, float volume) {
  if (!ProductionAudioReady()) return false;
  if (m_AudioChannels > 0 &&
      Audio::GetActiveOneShotCount() >= m_AudioChannels) {
    return false;
  }
  return Audio::TryPlayOneShot(*m_AudioEngine, clip, bus,
                               ProductionAudioBusGains(), position, volume);
}

Audio::AudioBusGains Application::BusGainsFromSettings(
    const EngineSettings::Audio& in) {
  const EngineSettings::Audio clean = SanitizeAudioSettings(in);
  Audio::AudioBusGains gains;
  gains.music = clean.musicVolume;
  gains.sfx = clean.sfxVolume;
  return gains;
}

bool Application::InitAudio() {
  // Headless/editor hosts stay device-free (same precedent as
  // ResourceManager/FileWatcher above).
  if (m_Headless) return true;
  if (!m_AudioEngine) m_AudioEngine = std::make_unique<OpenALAudioEngine>();
  if (!m_AudioEngine->Init()) {
    // Audio is non-critical: a missing device must never abort startup.
    // The engine object stays alive in its Failed state so callers can
    // observe ProductionAudioReady() == false honestly.
    Log::Warn("[Audio] device init failed; continuing without audio");
    return true;
  }
  // InitWindow already cached sanitized settings (ApplyEngineSettings
  // ran before this subsystem); push the master gain now that the
  // backend exists (pre-init SetMasterVolume is rejected by design).
  ApplyAudioSettingsToEngine();
  Log::Info("[Audio] initialized (master volume {})", m_AudioMasterVolume);
  return true;
}

void Application::ShutdownAudio() {
  if (!m_AudioEngine) return;
  Audio::StopAllOneShots(*m_AudioEngine);
  if (m_AudioEngine->IsInitialized()) (void)m_AudioEngine->Shutdown();
  m_AudioEngine.reset();
}

void Application::ApplyAudioSettingsToEngine() {
  if (!m_AudioEngine || !m_AudioEngine->IsInitialized()) return;
  const AudioStatus status =
      m_AudioEngine->SetMasterVolume(m_AudioMasterVolume);
  if (status != AudioStatus::Ok) {
    Log::Warn("[Audio] master volume apply failed (status {})",
              static_cast<int>(status));
  }
}

bool Application::ProductionAudioReady() const {
  return m_AudioEngine && m_AudioEngine->IsInitialized();
}

void Application::WireMenuManagerCallbacks() {
  m_SyncingMenuManager = true;
  m_MenuManager.SetFullscreenChangedCallback([this](bool fullscreen) {
    if (m_Window) ApplyFullscreenToWindow(fullscreen);
    if (m_SyncingMenuManager) return;
    EngineSettings::Graphics gfx = m_EngineSettings.GetGraphics();
    if (gfx.fullscreen != fullscreen) {
      gfx.fullscreen = fullscreen;
      m_EngineSettings.SetGraphics(gfx);
      PersistLiveSettings();
    }
  });
  m_MenuManager.SetMasterVolumeChangedCallback([this](float volume) {
    if (m_SyncingMenuManager) return;
    SetProductionAudioMasterVolume(volume);
  });
  m_MenuManager.SetSfxVolumeChangedCallback([this](float volume) {
    if (m_SyncingMenuManager) return;
    const float clean =
        std::isfinite(volume) ? std::clamp(volume, 0.0f, 1.0f) : 1.0f;
    m_AudioSfxVolume = clean;
    EngineSettings::Audio audio = m_EngineSettings.GetAudio();
    if (audio.sfxVolume != clean) {
      audio.sfxVolume = clean;
      m_EngineSettings.SetAudio(audio);
      PersistLiveSettings();
    }
  });
  m_SyncingMenuManager = false;
}

void Application::PersistLiveSettings() {
  if (m_SettingsPath.empty()) return;
  if (!m_EngineSettings.Save(m_SettingsPath)) {
    Log::Warn("[Settings] failed to auto-save live settings to {}",
              m_SettingsPath);
    return;
  }
  std::error_code ec;
  const auto writeTime =
      std::filesystem::last_write_time(m_SettingsPath, ec);
  if (!ec) m_SettingsLastWrite = writeTime;
}

bool Application::SaveEngineSettingsFile(const std::string& path) {
  const bool ok = m_EngineSettings.Save(path);
  if (ok) {
    if (m_SettingsPath.empty()) m_SettingsPath = path;
    if (m_SettingsPath == path) {
      std::error_code ec;
      const auto writeTime = std::filesystem::last_write_time(path, ec);
      if (!ec) m_SettingsLastWrite = writeTime;
    }
  }
  return ok;
}

void Application::LoadEngineSettingsFile(const std::string& path) {
  (void)m_EngineSettings.Load(path);
  if (m_SettingsPath.empty()) m_SettingsPath = path;
  ApplyEngineSettings(true);
  if (m_SettingsPath == path) {
    std::error_code ec;
    const auto writeTime = std::filesystem::last_write_time(path, ec);
    if (!ec) m_SettingsLastWrite = writeTime;
  }
}

void Application::LoadEngineSettingsSnapshot(const std::string& path) {
  // Start from defaults so keys absent from the new snapshot cannot inherit
  // values from a previously loaded project/settings file.
  m_EngineSettings.RestoreDefaults();
  (void)m_EngineSettings.Load(path);
  ApplyEngineSettings(true);
}

bool Application::PollEngineSettingsHotReload() {
  const std::string watchPath =
      m_SettingsPath.empty() ? std::string(kEngineSettingsPath)
                             : m_SettingsPath;
  if (!EngineSettingsFileChanged(watchPath, m_SettingsLastWrite)) return false;
  m_EngineSettings.Load(watchPath);
  m_SettingsPath = watchPath;
  ApplyEngineSettings(true);
  Log::Info("[Settings] reloaded from {}", watchPath);
  return true;
}

void Application::ResetEngineSettingsToDefaults() {
  m_EngineSettings.RestoreDefaults();
  ApplyEngineSettings(true);
  PersistLiveSettings();
}

void Application::SetProductionCameraSensitivity(float sensitivity) {
  if (!std::isfinite(sensitivity) || sensitivity <= 0.0f) return;
  m_CameraSensitivity = sensitivity;
  m_EditorCamera.SetMouseSensitivity(sensitivity);
  if (m_Production3DCamera)
    m_Production3DCamera->SetMouseSensitivity(sensitivity);
}

void Application::SetProductionCameraInvertY(bool invert) {
  m_CameraInvertY = invert;
  m_EditorCamera.SetInvertY(invert);
  if (m_Production3DCamera) m_Production3DCamera->SetInvertY(invert);
}

void Application::SetProductionTargetFpsCap(int32_t cap) {
  m_TargetFpsCap = std::clamp(cap, 0, 1000);
  EngineSettings::Graphics gfx = m_EngineSettings.GetGraphics();
  gfx.targetFPS = m_TargetFpsCap;
  m_EngineSettings.SetGraphics(gfx);
  PersistLiveSettings();
}

void Application::SetProductionDrawCallLimit(int32_t limit) {
  m_DrawCallLimit = std::clamp(limit, 0, 100000);
  EngineSettings::Graphics gfx = m_EngineSettings.GetGraphics();
  gfx.drawCallLimit = m_DrawCallLimit;
  m_EngineSettings.SetGraphics(gfx);
  if (auto* context = GetRenderContext()) {
    context->SetDrawCallLimit(static_cast<uint32>(m_DrawCallLimit));
  }
  PersistLiveSettings();
}

namespace {
int32_t SnapMsaaSamples(int32_t requested) {
  return requested >= 8 ? 8 : requested >= 4 ? 4 : requested >= 2 ? 2 : 0;
}
} // namespace

void Application::SetProductionMsaaSamples(int32_t samples) {
  EngineSettings::Graphics gfx = m_EngineSettings.GetGraphics();
  gfx.msaaSamples = SnapMsaaSamples(samples);
  m_EngineSettings.SetGraphics(gfx);
  PersistLiveSettings();
}

int32_t Application::ProductionMsaaSamples() const {
  return SnapMsaaSamples(m_EngineSettings.GetGraphics().msaaSamples);
}

bool Application::SetProductionVSync(bool enabled) {
  m_VSyncEnabled = enabled;
  EngineSettings::Graphics gfx = m_EngineSettings.GetGraphics();
  gfx.vsync = enabled;
  m_EngineSettings.SetGraphics(gfx);
  PersistLiveSettings();
  if (m_Window) m_Window->SetVSync(enabled);
  return m_Window != nullptr;
}

bool Application::SetProductionCursorVisible(bool visible) {
  m_CursorVisible = visible;
  if (m_Window) m_Window->SetCursorVisible(visible);
  return m_Window != nullptr;
}

bool Application::SetProductionCrosshairStyle(const std::string& style) {
  if (style != "cross" && style != "dot" && style != "t") return false;
  m_CrosshairStyle = style;
  return true;
}

void Application::DrawCrosshairOverlay() {
  if (!m_IsPlaying || !m_CrosshairEnabled || !ImGui::GetCurrentContext()) return;
  const ImGuiIO& io = ImGui::GetIO();
  if (io.DisplaySize.x <= 0.0f || io.DisplaySize.y <= 0.0f) return;
  ImDrawList* draw = ImGui::GetForegroundDrawList();
  if (!draw) return;
  const ImVec2 center(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f);
  const ImU32 shadow = IM_COL32(0, 0, 0, 160);
  const ImU32 color = IM_COL32(255, 255, 255, 220);
  const auto line = [&](const ImVec2& a, const ImVec2& b) {
    draw->AddLine(a, b, shadow, 3.5f);
    draw->AddLine(a, b, color, 1.5f);
  };
  if (m_CrosshairStyle == "dot") {
    draw->AddCircleFilled(center, 3.5f, shadow);
    draw->AddCircleFilled(center, 2.0f, color);
    return;
  }
  if (m_CrosshairStyle == "t") {
    line(ImVec2(center.x - 10.0f, center.y - 6.0f),
         ImVec2(center.x + 10.0f, center.y - 6.0f));
    line(ImVec2(center.x, center.y - 6.0f),
         ImVec2(center.x, center.y + 8.0f));
    return;
  }
  line(ImVec2(center.x - 10.0f, center.y),
       ImVec2(center.x - 3.0f, center.y));
  line(ImVec2(center.x + 3.0f, center.y),
       ImVec2(center.x + 10.0f, center.y));
  line(ImVec2(center.x, center.y - 10.0f),
       ImVec2(center.x, center.y - 3.0f));
  line(ImVec2(center.x, center.y + 3.0f),
       ImVec2(center.x, center.y + 10.0f));
}

bool Application::SetProductionWindowSize(int32_t width, int32_t height) {
  if (width <= 0 || height <= 0) return false;
  width = std::clamp(width, 320, 16384);
  height = std::clamp(height, 200, 16384);
  m_PendingWindowWidth = width;
  m_PendingWindowHeight = height;
  EngineSettings::Graphics gfx = m_EngineSettings.GetGraphics();
  gfx.windowWidth = width;
  gfx.windowHeight = height;
  m_EngineSettings.SetGraphics(gfx);
  PersistLiveSettings();
  // Match Preferences Save & Apply: a fullscreen window is not resized; the
  // stored windowed size is applied when fullscreen is left.
  if (m_Window && !m_Window->IsFullscreen()) {
    m_Window->SetWindowSize(width, height);
  }
  return m_Window != nullptr;
}

void Application::ProductionWindowSize(int32_t* outWidth,
                                       int32_t* outHeight) const {
  if (outWidth) *outWidth = m_PendingWindowWidth;
  if (outHeight) *outHeight = m_PendingWindowHeight;
}

void Application::ApplyFullscreenToWindow(bool fullscreen) {
  if (!m_Window) return;
  const bool wasFullscreen = m_Window->IsFullscreen();
  m_Window->SetFullscreen(fullscreen, ProductionFullscreenMonitor());
  // Leaving fullscreen restores the windowed size; prefer the latest stored
  // windowed size over whatever the window captured when entering fullscreen.
  if (wasFullscreen && !fullscreen && m_PendingWindowWidth > 0 &&
      m_PendingWindowHeight > 0) {
    m_Window->SetWindowSize(m_PendingWindowWidth, m_PendingWindowHeight);
  }
}

bool Application::TryBeginProductionDrawCall() {
  if (auto* context = GetRenderContext()) {
    return context->TryConsumeDrawCall();
  }
  return true;
}

int32_t Application::ProductionMonitorCount() const {
  if (!m_Window) return 0;
  const int count = m_Window->GetMonitorCount();
  return count > 0 ? static_cast<int32_t>(count) : 0;
}

int32_t Application::ProductionFullscreenMonitor() const {
  int32_t index =
      std::clamp(m_EngineSettings.GetGraphics().fullscreenMonitor, 0, 15);
  if (m_Window) {
    const int count = m_Window->GetMonitorCount();
    if (count > 0 && index >= count) {
      index = m_Window->GetPrimaryMonitorIndex();
      if (index < 0 || index >= count) index = 0;
    }
  }
  return index;
}

bool Application::SetProductionFullscreenMonitor(int32_t monitorIndex) {
  if (monitorIndex < 0 || monitorIndex > 15) return false;
  if (m_Window) {
    const int count = m_Window->GetMonitorCount();
    if (count > 0 && monitorIndex >= count) return false;
  }
  EngineSettings::Graphics gfx = m_EngineSettings.GetGraphics();
  if (gfx.fullscreenMonitor != monitorIndex) {
    gfx.fullscreenMonitor = monitorIndex;
    m_EngineSettings.SetGraphics(gfx);
    PersistLiveSettings();
  }
  if (m_Window && m_Window->IsFullscreen()) {
    ApplyFullscreenToWindow(true);
  }
  return true;
}

bool Application::SetProductionFullscreen(bool fullscreen) {
  if (!m_Window) return false;
  // Keep MenuManager and the live window on one fullscreen state so a later
  // settings reload / in-game Settings page cannot disagree with the window.
  // Guard the sync so the MenuManager callback does not re-apply/persist.
  m_SyncingMenuManager = true;
  if (m_MenuManager.IsFullscreen() != fullscreen) {
    m_MenuManager.SetFullscreen(fullscreen);
  }
  m_SyncingMenuManager = false;
  ApplyFullscreenToWindow(fullscreen);
  EngineSettings::Graphics gfx = m_EngineSettings.GetGraphics();
  if (gfx.fullscreen != fullscreen) {
    gfx.fullscreen = fullscreen;
    m_EngineSettings.SetGraphics(gfx);
    PersistLiveSettings();
  }
  return true;
}

bool Application::ToggleProductionFullscreen() {
  if (!m_Window) return false;
  return SetProductionFullscreen(!m_Window->IsFullscreen());
}

void Application::SetProductionAudioMasterVolume(float volume) {
  const float clean =
      std::isfinite(volume) ? std::clamp(volume, 0.0f, 1.0f) : 1.0f;
  m_AudioMasterVolume = clean;
  m_AudioPreMuteVolume = m_AudioMasterVolume;
  m_AudioMuted = false;
  EngineSettings::Audio audio = m_EngineSettings.GetAudio();
  if (audio.masterVolume != clean || audio.muted) {
    audio.masterVolume = clean;
    audio.muted = false;
    m_EngineSettings.SetAudio(audio);
    PersistLiveSettings();
  }
  // Console/runtime volume changes must update the in-game Settings page too;
  // guard the sync so the MenuManager callback does not re-enter this setter.
  m_SyncingMenuManager = true;
  if (std::abs(m_MenuManager.GetMasterVolume() - clean) > 1e-6f) {
    m_MenuManager.SetMasterVolume(clean);
  }
  m_SyncingMenuManager = false;
  ApplyAudioSettingsToEngine();
}

void Application::SetProductionAudioMuted(bool muted) {
  if (muted == m_AudioMuted) return;
  if (muted) {
    m_AudioPreMuteVolume = m_AudioMasterVolume;
    m_AudioMasterVolume = 0.0f;
  } else {
    m_AudioMasterVolume = m_AudioPreMuteVolume;
  }
  m_AudioMuted = muted;
  EngineSettings::Audio audio = m_EngineSettings.GetAudio();
  if (audio.muted != muted) {
    audio.muted = muted;
    m_EngineSettings.SetAudio(audio);
    PersistLiveSettings();
  }
  ApplyAudioSettingsToEngine();
}

bool Application::RestartProductionAudio() {
  ShutdownAudio();
  (void)InitAudio();
  return ProductionAudioReady();
}

void Application::SetProductionShadowEnabled(bool enabled) {
  m_ProductionShadowEnabled = enabled;
  if (m_Production3DMeshRenderer) {
    m_Production3DMeshRenderer->SetShadowEnabled(enabled &&
                                                 ProductionShadowValid());
  }
}

bool Application::SetProductionExposure(float exposure) {
  if (!std::isfinite(exposure) || exposure < 0.05f || exposure > 16.0f) {
    return false;
  }
  m_ProductionExposure = exposure;
  if (m_Production3DMeshRenderer)
    m_Production3DMeshRenderer->SetExposure(exposure);
  return true;
}

bool Application::ProductionShadowValid() const {
  return m_ProductionShadowMapper != nullptr &&
         m_ProductionShadowMapper->IsValid();
}

uint32_t Application::ProductionShadowMapSize() const {
  return m_ProductionShadowMapper ? m_ProductionShadowMapper->GetMapSize() : 0;
}

void Application::SetProductionHiZEnabled(bool enabled) {
  m_ProductionHiZEnabled = enabled;
  if (!enabled && m_Production3DMeshRenderer &&
      m_ProductionHiZCallbackInstalled) {
    m_Production3DMeshRenderer->SetHiZOcclusionTest(nullptr);
    m_ProductionHiZCallbackInstalled = false;
  }
  // Enabling installs lazily inside RenderProduction3DFrame (the
  // renderer is created there on first use).
}

bool Application::ProductionHiZReady() const {
  return m_ProductionHiZ && m_ProductionHiZ->IsReady();
}

uint32_t Application::ProductionHiZCulledCount() const {
  return m_Production3DMeshRenderer ? m_Production3DMeshRenderer->HiZCulledCount()
                                    : 0;
}

bool Application::ProductionHiZOccluded(float nearestForwardDepth,
                                        float ndcMinX, float ndcMinY,
                                        float ndcMaxX, float ndcMaxY) {
  if (m_ProductionHiZSuppressed || !ProductionHiZReady()) return false;
  // NDC->pixel->level->compare math lives in HiZPyramid::QueryOccluded
  // so the exact production logic is component-testable (9.218).
  return m_ProductionHiZ->QueryOccluded(nearestForwardDepth, ndcMinX,
                                        ndcMinY, ndcMaxX, ndcMaxY);
}

void Application::ScaledRenderSize(uint32_t width, uint32_t height,
                                   float scale, uint32_t* outWidth,
                                   uint32_t* outHeight) {
  const float effective =
      (std::isfinite(scale) && scale > 0.0f) ? scale : 1.0f;
  const auto scaleOne = [effective](uint32_t v) {
    const long rounded = std::lround(static_cast<double>(v) * effective);
    return static_cast<uint32_t>(std::max(1L, rounded));
  };
  if (outWidth) *outWidth = scaleOne(width);
  if (outHeight) *outHeight = scaleOne(height);
}

uint32_t Application::EnsureProductionMsaaTarget(uint32_t width,
                                                 uint32_t height) {
  if (!m_GL || width == 0 || height == 0) return 0;
  // Quality tier from engine settings, snapped down to a supported
  // sample count (0 = single-sample).
  const int32_t requestedMsaa = m_EngineSettings.GetGraphics().msaaSamples;
  const GLsizei kSamples =
      static_cast<GLsizei>(SnapMsaaSamples(requestedMsaa));
  // MSAA always renders through an offscreen target; single-sample rendering
  // also needs one when render scale differs from the presentation target so
  // the scaled resolve (and RenderGraph pass viewport) can blit back.
  const bool scaledTarget =
      m_ActiveRenderWidth > 0 || m_ActiveRenderHeight > 0;
  const bool needsOffscreen = kSamples > 0 || scaledTarget;
  if (!needsOffscreen) {
    if (m_ProductionMsaaFbo != 0) {
      m_GL->DeleteFramebuffers(1, &m_ProductionMsaaFbo);
      m_ProductionMsaaFbo = 0;
    }
    if (m_ProductionMsaaColorRb != 0) {
      m_GL->DeleteRenderbuffers(1, &m_ProductionMsaaColorRb);
      m_ProductionMsaaColorRb = 0;
    }
    if (m_ProductionMsaaDepthRb != 0) {
      m_GL->DeleteRenderbuffers(1, &m_ProductionMsaaDepthRb);
      m_ProductionMsaaDepthRb = 0;
    }
    m_ProductionMsaaWidth = 0;
    m_ProductionMsaaHeight = 0;
    m_ProductionMsaaSamples = 0;
    return 0;
  }
  if (m_ProductionMsaaFbo != 0 &&
      m_ProductionMsaaWidth == width && m_ProductionMsaaHeight == height &&
      m_ProductionMsaaSamples == static_cast<uint32_t>(kSamples))
    return m_ProductionMsaaFbo;
  if (m_ProductionMsaaFbo != 0) {
    m_GL->DeleteFramebuffers(1, &m_ProductionMsaaFbo);
    m_ProductionMsaaFbo = 0;
  }
  if (m_ProductionMsaaColorRb != 0) {
    m_GL->DeleteRenderbuffers(1, &m_ProductionMsaaColorRb);
    m_ProductionMsaaColorRb = 0;
  }
  if (m_ProductionMsaaDepthRb != 0) {
    m_GL->DeleteRenderbuffers(1, &m_ProductionMsaaDepthRb);
    m_ProductionMsaaDepthRb = 0;
  }
  m_ProductionMsaaSamples = 0;
  m_GL->GenRenderbuffers(1, &m_ProductionMsaaColorRb);
  m_GL->BindRenderbuffer(GL_RENDERBUFFER, m_ProductionMsaaColorRb);
  if (kSamples > 0) {
    m_GL->RenderbufferStorageMultisample(GL_RENDERBUFFER, kSamples, GL_RGBA8,
                                         static_cast<GLsizei>(width),
                                         static_cast<GLsizei>(height));
  } else {
    m_GL->RenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8,
                              static_cast<GLsizei>(width),
                              static_cast<GLsizei>(height));
  }
  m_GL->GenRenderbuffers(1, &m_ProductionMsaaDepthRb);
  m_GL->BindRenderbuffer(GL_RENDERBUFFER, m_ProductionMsaaDepthRb);
  if (kSamples > 0) {
    m_GL->RenderbufferStorageMultisample(GL_RENDERBUFFER, kSamples,
                                         GL_DEPTH_COMPONENT24,
                                         static_cast<GLsizei>(width),
                                         static_cast<GLsizei>(height));
  } else {
    m_GL->RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24,
                              static_cast<GLsizei>(width),
                              static_cast<GLsizei>(height));
  }
  m_GL->GenFramebuffers(1, &m_ProductionMsaaFbo);
  m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionMsaaFbo);
  m_GL->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                GL_RENDERBUFFER, m_ProductionMsaaColorRb);
  m_GL->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                                GL_RENDERBUFFER, m_ProductionMsaaDepthRb);
  const bool complete =
      m_GL->CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
  m_GL->BindFramebuffer(GL_FRAMEBUFFER, 0);
  if (!complete) {
    if (kSamples > 0) {
      Log::Warn("[MSAA] multisample target incomplete; single-sample fallback");
    } else {
      Log::Warn("[RenderScale] offscreen target incomplete; direct rendering fallback");
    }
    m_GL->DeleteFramebuffers(1, &m_ProductionMsaaFbo);
    m_ProductionMsaaFbo = 0;
    m_GL->DeleteRenderbuffers(1, &m_ProductionMsaaColorRb);
    m_ProductionMsaaColorRb = 0;
    m_GL->DeleteRenderbuffers(1, &m_ProductionMsaaDepthRb);
    m_ProductionMsaaDepthRb = 0;
    m_ProductionMsaaWidth = 0;
    m_ProductionMsaaHeight = 0;
    m_ProductionMsaaSamples = 0;
    return 0;
  }
  m_ProductionMsaaWidth = width;
  m_ProductionMsaaHeight = height;
  m_ProductionMsaaSamples = static_cast<uint32_t>(kSamples);
  return m_ProductionMsaaFbo;
}

void Application::BeginProductionMsaaTarget() {
  if (!m_GL || m_ProductionMsaaFbo == 0) return;
  const bool scissorWasEnabled = m_GL->IsEnabled(GL_SCISSOR_TEST) != 0;
  m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionMsaaFbo);
  if (scissorWasEnabled) m_GL->Disable(GL_SCISSOR_TEST);
  // Scaled render (full-frame mode only): the caller's viewport is in
  // presentation pixels; without this the scene would render into the
  // scaled target at presentation-sized viewport coords (clipped).
  if (m_ActiveRenderWidth > 0)
    m_GL->Viewport(0, 0, static_cast<GLint>(m_ActiveRenderWidth),
                   static_cast<GLint>(m_ActiveRenderHeight));
  m_GL->Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  if (scissorWasEnabled) m_GL->Enable(GL_SCISSOR_TEST);
}

void Application::ResolveProductionMsaa(uint32_t width, uint32_t height) {
  if (!m_GL || m_ProductionMsaaFbo == 0 || m_ProductionRenderTargetFbo == 0)
    return;
  m_GL->BindFramebuffer(GL_READ_FRAMEBUFFER, m_ProductionMsaaFbo);
  m_GL->BindFramebuffer(GL_DRAW_FRAMEBUFFER, m_ProductionRenderTargetFbo);
  const uint32_t srcW = m_ProductionMsaaWidth;
  const uint32_t srcH = m_ProductionMsaaHeight;
  // The presentation FBO may still advertise multiple draw buffers (color +
  // Object-ID attachment). A color blit from the multisample target is
  // rejected when a non-color-compatible extra draw buffer is active, which
  // used to invalidate the whole combined color+depth blit. Restrict the draw
  // target to attachment 0 for the resolve; later pick passes set their own
  // draw buffers explicitly.
  const GLenum colorDrawBuffer = GL_COLOR_ATTACHMENT0;
  m_GL->DrawBuffers(1, &colorDrawBuffer);
  if (srcW == width && srcH == height) {
    // Depth blits alongside color so the cavity/AO post (which samples the
    // presentation depth texture) sees the same surface the resolve drew.
    m_GL->BlitFramebuffer(0, 0, static_cast<GLint>(width),
                          static_cast<GLint>(height), 0, 0,
                          static_cast<GLint>(width), static_cast<GLint>(height),
                          GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT, GL_NEAREST);
  } else {
    // Scaled resolve: color LINEAR (the scaling filter), depth NEAREST
    // (the only legal filter for depth blits). One blit cannot mix
    // filters per attachment, so split by buffer kind.
    m_GL->BlitFramebuffer(0, 0, static_cast<GLint>(srcW),
                          static_cast<GLint>(srcH), 0, 0,
                          static_cast<GLint>(width), static_cast<GLint>(height),
                          GL_COLOR_BUFFER_BIT, GL_LINEAR);
    m_GL->BlitFramebuffer(0, 0, static_cast<GLint>(srcW),
                          static_cast<GLint>(srcH), 0, 0,
                          static_cast<GLint>(width), static_cast<GLint>(height),
                          GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    // Restore the presentation-sized viewport for downstream post passes.
    m_GL->Viewport(0, 0, static_cast<GLint>(width), static_cast<GLint>(height));
  }
  m_GL->BindFramebuffer(GL_READ_FRAMEBUFFER, m_ProductionRenderTargetFbo);
  m_GL->BindFramebuffer(GL_DRAW_FRAMEBUFFER, m_ProductionRenderTargetFbo);
}

void Application::SetProductionIBLEnabled(bool enabled) {
  m_ProductionIBLEnabled = enabled;
  if (!m_Production3DMeshRenderer) return;
  if (enabled && m_ProductionIBLBaked && m_ProductionIBLBaker &&
      m_ProductionIBLBaker->IsComputed()) {
    m_Production3DMeshRenderer->SetIBL(&m_ProductionIBLBaker->GetResult());
  } else {
    m_Production3DMeshRenderer->SetIBL(nullptr);
  }
}

bool Application::SetProductionIBLSourcePath(const std::string& path) {
  // Record the attempt first: the environment state reports the source the
  // baker tried, even when the file is missing or the bake fails.
  m_ProductionIBLSourcePath = path;
  if (!m_ProductionIBLBaker) {
    m_ProductionIBLBaker = std::make_shared<Rendering::IBLBaker>();
  }
  m_ProductionIBLBaker->SetDrawCallSink(GetRenderContext());
  if (m_ProductionIBLBaker->Initialize(m_Factory, path) &&
      m_ProductionIBLBaker->ComputeAll()) {
    m_ProductionIBLBaked = true;
    SetProductionIBLEnabled(m_ProductionIBLEnabled);
    Log::Info("[E2.3] IBL baked from {}", path);
    return true;
  }
  m_ProductionIBLBaked = false;
  if (m_Production3DMeshRenderer) {
    m_Production3DMeshRenderer->SetIBL(nullptr);
  }
  Log::Warn("[E2.3] IBL unavailable for {}; Shaded keeps its single ambient term",
            path);
  return false;
}

bool Application::RenderMaterialPreview(
    IRenderContext& context,
    const std::shared_ptr<const AssetImport::MeshMaterialBinding>& binding,
    float yawDegrees, std::vector<uint8_t>& outRgba, uint32_t& outWidth,
    uint32_t& outHeight) {
  outRgba.clear();
  outWidth = 0;
  outHeight = 0;
  constexpr uint32_t kPreviewSize = 256;
  if (!binding || !m_GL) return false;
  if (!m_Production3DRenderReady &&
      !InitProduction3DRenderResources(context)) {
    return false;
  }
  if (!m_Production3DMeshRenderer) return false;

  // Lazily create the preview sphere + offscreen target. The sphere rides
  // the production MeshRenderer under a reserved sentinel GUID identity so
  // its binding can never collide with a real project asset.
  if (!m_MaterialPreviewObject) {
    m_MaterialPreviewSphere =
        std::make_shared<Mesh>(Mesh::CreateSphere(1.0f, 32));
    m_MaterialPreviewObject =
        std::make_shared<GameObject>("MaterialPreviewSphere");
    auto* mc = m_MaterialPreviewObject->AddComponent<MeshComponent>();
    mc->SetMesh(m_MaterialPreviewSphere);
    mc->SetMeshGuid(
        ResourceGUID::FromHex("ffffffffffffffffffffffffffffffff"));
    mc->m_Visible = true;
  }
  if (m_MaterialPreviewFbo == 0) {
    m_GL->GenTextures(1, &m_MaterialPreviewColorTex);
    m_GL->BindTexture(GL_TEXTURE_2D, m_MaterialPreviewColorTex);
    m_GL->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kPreviewSize, kPreviewSize, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    m_GL->GenTextures(1, &m_MaterialPreviewDepthTex);
    m_GL->BindTexture(GL_TEXTURE_2D, m_MaterialPreviewDepthTex);
    m_GL->TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, kPreviewSize,
                     kPreviewSize, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT,
                     nullptr);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    m_GL->GenFramebuffers(1, &m_MaterialPreviewFbo);
    m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_MaterialPreviewFbo);
    m_GL->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D, m_MaterialPreviewColorTex, 0);
    m_GL->FramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                               GL_TEXTURE_2D, m_MaterialPreviewDepthTex, 0);
    const GLenum status = m_GL->CheckFramebufferStatus(GL_FRAMEBUFFER);
    m_GL->BindTexture(GL_TEXTURE_2D, 0);
    m_GL->BindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
      m_GL->DeleteFramebuffers(1, &m_MaterialPreviewFbo);
      m_GL->DeleteTextures(1, &m_MaterialPreviewColorTex);
      m_GL->DeleteTextures(1, &m_MaterialPreviewDepthTex);
      m_MaterialPreviewFbo = 0;
      m_MaterialPreviewColorTex = 0;
      m_MaterialPreviewDepthTex = 0;
      Log::Warn("[MaterialPreview] offscreen target incomplete");
      return false;
    }
  }

  auto* renderer = m_Production3DMeshRenderer.get();
  auto* mc = m_MaterialPreviewObject->GetComponent<MeshComponent>();
  if (!mc) return false;
  const auto gpu =
      renderer->EnsureGpuMesh(m_MaterialPreviewSphere, mc->GetAssetIdentity());
  if (!gpu) return false;
  renderer->SetMeshMaterialBinding(gpu->Key(), binding);

  GLint savedViewport[4] = {0, 0, 0, 0};
  m_GL->GetIntegerv(GL_VIEWPORT, savedViewport);
  m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_MaterialPreviewFbo);
  const GLenum drawBuffers[1] = {GL_COLOR_ATTACHMENT0};
  m_GL->DrawBuffers(1, drawBuffers);
  m_GL->Viewport(0, 0, static_cast<GLint>(kPreviewSize),
                 static_cast<GLint>(kPreviewSize));
  m_GL->Enable(GL_DEPTH_TEST);
  m_GL->DepthFunc(GL_LESS);
  m_GL->DepthMask(GL_TRUE);
  m_GL->ClearColor(0.15f, 0.15f, 0.20f, 1.0f);
  m_GL->Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

  const float yawRad = yawDegrees * 3.14159265f / 180.0f;
  const glm::vec3 eye(std::sin(yawRad) * 3.2f, 0.0f, std::cos(yawRad) * 3.2f);
  const glm::mat4 view = glm::lookAt(eye, glm::vec3(0.0f),
                                     glm::vec3(0.0f, 1.0f, 0.0f));
  const glm::mat4 proj =
      glm::perspective(glm::radians(45.0f), 1.0f, 0.1f, 10.0f);
  Mat4 viewMat{};
  Mat4 projMat{};
  std::memcpy(viewMat.Data(), glm::value_ptr(view), sizeof(glm::mat4));
  std::memcpy(projMat.Data(), glm::value_ptr(proj), sizeof(glm::mat4));
  renderer->SetCameraMatrices(viewMat, projMat, Vec3(eye.x, eye.y, eye.z));
  renderer->SetLightProbes({});
  context.SetViewMode(ViewMode::Normal);
  renderer->Render({m_MaterialPreviewObject.get()});

  outRgba.resize(static_cast<size_t>(kPreviewSize) * kPreviewSize * 4);
  m_GL->ReadBuffer(GL_COLOR_ATTACHMENT0);
  m_GL->ReadPixels(0, 0, static_cast<GLsizei>(kPreviewSize),
                   static_cast<GLsizei>(kPreviewSize), GL_RGBA,
                   GL_UNSIGNED_BYTE, outRgba.data());
  const GLenum glError = m_GL->GetError();

  renderer->RemoveMeshGpuResource(gpu->Key());
  m_GL->BindFramebuffer(GL_FRAMEBUFFER, 0);
  m_GL->Viewport(savedViewport[0], savedViewport[1], savedViewport[2],
                 savedViewport[3]);
  if (glError != GL_NO_ERROR) {
    outRgba.clear();
    Log::Warn("[MaterialPreview] readback produced a GL error");
    return false;
  }
  outWidth = kPreviewSize;
  outHeight = kPreviewSize;
  return true;
}

bool Application::ProductionLightProbeBaked(uint64_t sceneEntityId) const {
  return m_LightProbeBakes.find(sceneEntityId) != m_LightProbeBakes.end();
}

bool Application::BakeLightProbe(Scene& scene, GameObject* probeObject,
                                 IRenderContext& context) {
  if (!probeObject || !m_GL) return false;
  auto* probe = probeObject->GetComponent<LightProbeComponent>();
  if (!probe || !probe->Enabled) return false;
  if (!m_Production3DRenderReady &&
      !InitProduction3DRenderResources(context)) {
    return false;
  }
  if (!m_Production3DMeshRenderer) return false;

  const auto& world = probeObject->GetTransform().GetWorldMatrix();
  const glm::vec3 eye(world.data[12], world.data[13], world.data[14]);

  std::vector<GameObject*> meshObjects;
  for (GameObject* obj : scene.GetAllEntities()) {
    if (!obj || !obj->IsActiveInHierarchy()) continue;
    auto* mc = obj->GetComponent<MeshComponent>();
    if (mc && mc->m_Visible && mc->HasMesh()) {
      meshObjects.push_back(obj);
    }
  }

  // Shared layout: 128 px inner face plus a gutter derived from kMaxLod on
  // each side (stride 144, atlas 432x288 at kMaxLod=3). The gutter continues
  // the view past the 90 degree face so mip filtering at tile borders never
  // blends a neighbouring face.
  namespace ProbeAtlas = Rendering::LightProbeAtlas;
  constexpr uint32_t kStride = ProbeAtlas::kStride;
  constexpr uint32_t kAtlasW = ProbeAtlas::kAtlasWidth;
  constexpr uint32_t kAtlasH = ProbeAtlas::kAtlasHeight;
  auto& bake = m_LightProbeBakes[probeObject->GetSceneEntityId()];
  if (bake.fbo == 0) {
    m_GL->GenTextures(1, &bake.colorTex);
    m_GL->BindTexture(GL_TEXTURE_2D, bake.colorTex);
    // RGBA16F keeps HDR environment radiance unclamped; the mip chain is
    // regenerated after each bake so diffuse samples can use a blurred mip
    // while reflections scale the LOD with roughness.
    m_GL->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, kAtlasW, kAtlasH, 0,
                     GL_RGBA, GL_FLOAT, nullptr);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                        GL_LINEAR_MIPMAP_LINEAR);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    m_GL->GenTextures(1, &bake.depthTex);
    m_GL->BindTexture(GL_TEXTURE_2D, bake.depthTex);
    m_GL->TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, kAtlasW, kAtlasH,
                     0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    m_GL->GenFramebuffers(1, &bake.fbo);
    m_GL->BindFramebuffer(GL_FRAMEBUFFER, bake.fbo);
    m_GL->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D, bake.colorTex, 0);
    m_GL->FramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                               GL_TEXTURE_2D, bake.depthTex, 0);
    const GLenum status = m_GL->CheckFramebufferStatus(GL_FRAMEBUFFER);
    m_GL->BindTexture(GL_TEXTURE_2D, 0);
    m_GL->BindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
      m_GL->DeleteFramebuffers(1, &bake.fbo);
      m_GL->DeleteTextures(1, &bake.colorTex);
      m_GL->DeleteTextures(1, &bake.depthTex);
      m_LightProbeBakes.erase(probeObject->GetSceneEntityId());
      Log::Warn("[LightProbe] bake atlas incomplete");
      return false;
    }
  }

  static const glm::vec3 kDirs[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0},
                                     {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
  static const glm::vec3 kUps[6] = {{0, 1, 0}, {0, 1, 0}, {0, 0, -1},
                                    {0, 0, 1}, {0, 1, 0}, {0, 1, 0}};
  glm::mat4 proj =
      glm::perspective(glm::radians(90.0f), 1.0f, 0.05f, 1000.0f);
  // Map the original 90 degree face onto the inner region of each tile;
  // the outer gutter continues the same view past the face edge.
  const float projScale =
      static_cast<float>(ProbeAtlas::kInnerSize) /
      static_cast<float>(ProbeAtlas::kStride);
  proj[0][0] *= projScale;
  proj[1][1] *= projScale;
  Mat4 projMat{};
  std::memcpy(projMat.Data(), glm::value_ptr(proj), sizeof(glm::mat4));

  GLint savedViewport[4] = {0, 0, 0, 0};
  m_GL->GetIntegerv(GL_VIEWPORT, savedViewport);
  GLint savedScissor[4] = {0, 0, 0, 0};
  m_GL->GetIntegerv(GL_SCISSOR_BOX, savedScissor);
  const bool scissorWasEnabled = m_GL->IsEnabled(GL_SCISSOR_TEST) != 0;
  m_GL->BindFramebuffer(GL_FRAMEBUFFER, bake.fbo);
  const GLenum drawBuffers[1] = {GL_COLOR_ATTACHMENT0};
  m_GL->DrawBuffers(1, drawBuffers);
  m_GL->Enable(GL_DEPTH_TEST);
  m_GL->DepthFunc(GL_LESS);
  m_GL->DepthMask(GL_TRUE);
  m_GL->ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
  m_GL->Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

  auto* renderer = m_Production3DMeshRenderer.get();
  // Capture the scene without previously baked probes so a re-bake cannot
  // feed its own (or another probe's) capture back into the new atlas.
  renderer->SetLightProbes({});
  const bool envFill = m_ProbeEnvReady && m_ProductionAOVao != 0;
  const bool hasEnvMap = envFill && m_ProductionIBLBaked &&
                         m_ProductionIBLEnabled && m_ProductionIBLBaker &&
                         m_ProductionIBLBaker->GetResult().IsValid();
  const Vec3 fallbackAmbient = renderer->GetAmbientColor();
  for (uint32_t face = 0; face < 6; ++face) {
    const glm::mat4 view =
        glm::lookAt(eye, eye + kDirs[face], kUps[face]);
    Mat4 viewMat{};
    std::memcpy(viewMat.Data(), glm::value_ptr(view), sizeof(glm::mat4));
    m_GL->Viewport(static_cast<GLint>((face % 3) * kStride),
                   static_cast<GLint>((face / 3) * kStride),
                   static_cast<GLint>(kStride), static_cast<GLint>(kStride));
    if (envFill) {
      // Capture the baked environment behind the meshes. The atlas mip
      // chain (generated below) provides the roughness-dependent blur, so
      // the base capture uses the prefiltered cube's sharpest level.
      m_GL->Disable(GL_DEPTH_TEST);
      m_GL->DepthMask(GL_FALSE);
      m_GL->BindVertexArray(m_ProductionAOVao);
      m_ProbeEnvShader->Bind();
      m_ProbeEnvShader->SetFloat("u_FaceNdcScale", ProbeAtlas::kFaceNdcScale);
      if (hasEnvMap) {
        m_ProductionIBLBaker->GetResult().prefilteredMap->Bind(0);
        m_ProbeEnvShader->SetInt("u_EnvMap", 0);
        m_ProbeEnvShader->SetFloat("u_Lod", 0.0f);
        m_ProbeEnvShader->SetInt("u_UseEnvMap", 1);
      } else {
        const float ambient[3] = {fallbackAmbient.x, fallbackAmbient.y,
                                  fallbackAmbient.z};
        m_ProbeEnvShader->SetVec3("u_FallbackColor", ambient);
        m_ProbeEnvShader->SetInt("u_UseEnvMap", 0);
      }
      m_ProbeEnvShader->SetInt("u_Face", static_cast<int>(face));
      if (TryBeginProductionDrawCall()) {
        m_GL->DrawArrays(GL_TRIANGLES, 0, 3);
      }
      m_GL->BindVertexArray(0);
      m_ProbeEnvShader->Unbind();
      m_GL->Enable(GL_DEPTH_TEST);
      m_GL->DepthMask(GL_TRUE);
    } else {
      // No env shader/VAO: still avoid a black backdrop by clearing this
      // tile to the scene's real ambient fallback color.
      m_GL->Enable(GL_SCISSOR_TEST);
      m_GL->Scissor(static_cast<GLint>((face % 3) * kStride),
                    static_cast<GLint>((face / 3) * kStride),
                    static_cast<GLsizei>(kStride),
                    static_cast<GLsizei>(kStride));
      m_GL->ClearColor(fallbackAmbient.x, fallbackAmbient.y,
                       fallbackAmbient.z, 1.0f);
      m_GL->Clear(GL_COLOR_BUFFER_BIT);
      m_GL->ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    }
    renderer->SetCameraMatrices(
        viewMat, projMat, Vec3(eye.x, eye.y, eye.z));
    context.SetViewMode(ViewMode::Normal);
    renderer->Render(meshObjects);
  }

  m_GL->BindFramebuffer(GL_FRAMEBUFFER, 0);
  m_GL->BindTexture(GL_TEXTURE_2D, bake.colorTex);
  m_GL->GenerateTextureMipmap(bake.colorTex);
  m_GL->BindTexture(GL_TEXTURE_2D, 0);
  m_GL->Scissor(savedScissor[0], savedScissor[1], savedScissor[2],
                savedScissor[3]);
  if (scissorWasEnabled) m_GL->Enable(GL_SCISSOR_TEST);
  else m_GL->Disable(GL_SCISSOR_TEST);
  m_GL->Viewport(savedViewport[0], savedViewport[1], savedViewport[2],
                 savedViewport[3]);
  return true;
}

bool Application::BakeNavMesh(Scene& scene, float cellSize,
                              float agentRadius, float agentHeight) {
  return m_NavMesh.Bake(scene, cellSize, agentRadius, agentHeight);
}

bool Application::FindNavMeshPath(const Vec3& from, const Vec3& to,
                                  std::vector<Vec3>& outPath) {
  return m_NavMesh.FindPath(from, to, outPath);
}

Rendering::GraphRetirementTicket Application::GetProductionGraphRetirementTicket() const {
  return m_ProductionRenderGraph
      ? m_ProductionRenderGraph->GetRetirementTicket()
      : Rendering::GraphRetirementTicket{};
}
void Application::SetProductionGridConfig(bool visible, float baseCellSize,
                                          float opacity, int32_t plane) {
  m_ProductionGridVisible = visible;
  m_ProductionGridBaseCellSize =
      std::clamp(std::isfinite(baseCellSize) ? baseCellSize : 1.0f,
                 0.01f, 1000.0f);
  m_ProductionGridOpacity =
      std::clamp(std::isfinite(opacity) ? opacity : 1.0f, 0.0f, 1.0f);
  m_ProductionGridPlane = std::clamp(plane, 0, 2);
}

void Application::RenderProductionGrid(
    Engine::Rendering::DebugDraw::DebugDraw &draw) {
  if (!m_ProductionGridVisible || !m_Production3DCamera) return;
  const float base = m_ProductionGridBaseCellSize;
  const float distance = std::max(0.01f, m_Production3DCamera->GetDistance());
  const float target = std::max(base, distance * 0.08f);
  float cell = base;
  while (cell < target && cell < 1000.0f) cell *= 2.0f;
  const float half = distance * 2.0f;
  const Engine::Vec3 focus = m_Production3DCamera->GetFocusPoint();
  const float opacity = m_ProductionGridOpacity;

  const Engine::Vec4 minor{0.30f, 0.30f, 0.34f, opacity * 0.35f};
  const Engine::Vec4 major{0.46f, 0.46f, 0.52f, opacity * 0.75f};
  const Engine::Vec4 xColor{0.62f, 0.24f, 0.26f, opacity};
  const Engine::Vec4 yColor{0.24f, 0.60f, 0.30f, opacity};
  const Engine::Vec4 zColor{0.22f, 0.36f, 0.68f, opacity};

  // plane 0 = XZ, 1 = XY, 2 = YZ. The two in-plane axes are mapped to U/V;
  // the remaining world axis stays at zero, so the grid passes through the
  // origin exactly like the original ground grid.
  int32_t uAxis = 0;
  int32_t vAxis = 2;
  Engine::Editor::GridPlaneAxes(m_ProductionGridPlane, &uAxis, &vAxis);
  const float uFocus = uAxis == 0 ? focus.x : focus.y;
  const float vFocus = vAxis == 1 ? focus.y : focus.z;
  const float uMin = std::floor((uFocus - half) / cell) * cell;
  const float uMax = std::ceil((uFocus + half) / cell) * cell;
  const float vMin = std::floor((vFocus - half) / cell) * cell;
  const float vMax = std::ceil((vFocus + half) / cell) * cell;

  const auto point = [&](float u, float v) {
    Engine::Vec3 p{0.0f, 0.0f, 0.0f};
    if (uAxis == 0) p.x = u; else p.y = u;
    if (vAxis == 1) p.y = v; else p.z = v;
    return p;
  };
  const Engine::Vec4 &uColor = uAxis == 0 ? xColor : yColor;
  const Engine::Vec4 &vColor = vAxis == 1 ? yColor : zColor;

  int uIndex = static_cast<int>(std::llround(uMin / cell));
  for (float u = uMin; u <= uMax + cell * 0.5f; u += cell, ++uIndex) {
    const Engine::Vec4 &color = (uIndex % 8 == 0) ? major : minor;
    draw.Line(point(u, vMin), point(u, vMax), color);
  }
  int vIndex = static_cast<int>(std::llround(vMin / cell));
  for (float v = vMin; v <= vMax + cell * 0.5f; v += cell, ++vIndex) {
    const Engine::Vec4 &color = (vIndex % 8 == 0) ? major : minor;
    draw.Line(point(uMin, v), point(uMax, v), color);
  }
  if (uMin <= 0.0f && uMax >= 0.0f) {
    draw.Line(point(0.0f, vMin), point(0.0f, vMax), vColor);
  }
  if (vMin <= 0.0f && vMax >= 0.0f) {
    draw.Line(point(uMin, 0.0f), point(uMax, 0.0f), uColor);
  }
}

void Application::SetProductionOverlayStyle(float opacity, float tintR,
                                           float tintG, float tintB,
                                           float markerScale,
                                           float lineWidth) {
  const auto finite = [](float value, float fallback) {
    return std::isfinite(value) ? value : fallback;
  };
  m_ProductionOverlayOpacity =
      std::clamp(finite(opacity, 1.0f), 0.0f, 1.0f);
  m_ProductionOverlayTintR = std::clamp(finite(tintR, 1.0f), 0.0f, 1.0f);
  m_ProductionOverlayTintG = std::clamp(finite(tintG, 1.0f), 0.0f, 1.0f);
  m_ProductionOverlayTintB = std::clamp(finite(tintB, 1.0f), 0.0f, 1.0f);
  m_ProductionOverlayMarkerScale =
      std::clamp(finite(markerScale, 1.0f), 0.25f, 4.0f);
  m_ProductionOverlayLineWidth =
      std::clamp(finite(lineWidth, 1.0f), 1.0f, 6.0f);
}

Engine::Vec4 Application::StyleOverlayColor(const Vec4 &color) const {
  return Vec4{std::clamp(color.x * m_ProductionOverlayTintR, 0.0f, 1.0f),
              std::clamp(color.y * m_ProductionOverlayTintG, 0.0f, 1.0f),
              std::clamp(color.z * m_ProductionOverlayTintB, 0.0f, 1.0f),
              std::clamp(color.w * m_ProductionOverlayOpacity, 0.0f, 1.0f)};
}

std::vector<std::string> Application::CollectSkinningBoneNames(
    const Scene &scene) const {
  std::vector<std::string> names;
  for (GameObject *obj : scene.GetAllEntities()) {
    if (!obj || !obj->IsActiveInHierarchy()) continue;
    auto *skin = obj->GetComponent<SkinningComponent>();
    if (!skin || !skin->IsVisible() || !skin->HasSkeleton()) continue;
    const auto skeleton = skin->GetSkeleton();
    if (!skeleton) continue;
    for (const auto &bone : skeleton->GetBones()) {
      if (!bone.name.empty()) names.push_back(bone.name);
    }
  }
  std::sort(names.begin(), names.end());
  names.erase(std::unique(names.begin(), names.end()), names.end());
  return names;
}

void Application::RenderProductionOverlays(
    Engine::Rendering::DebugDraw::DebugDraw &draw,
    const std::vector<GameObject *> &meshObjects, const Scene &scene) {
  // Style applies to the whole overlay batch for this frame. The backend clamps
  // the requested width to the driver-reported aliased line range, so width is
  // a real presentation knob rather than a hard-coded 1px assumption.
  (void)draw.SetLineWidth(m_ProductionOverlayLineWidth);
  if ((m_ProductionOverlayMask & 64u) != 0) {
    // Mesh vertex normals. Capped so a dense mesh cannot turn the overlay
    // into a multi-thousand-line frame.
    const Engine::Vec4 color = StyleOverlayColor({0.35f, 0.90f, 1.0f, 0.90f});
    int budget = 2000;
    for (GameObject *obj : meshObjects) {
      if (budget <= 0) break;
      if (!obj) continue;
      auto *mc = obj->GetComponent<MeshComponent>();
      if (!mc || !mc->m_Visible || !mc->HasMesh()) continue;
      const auto mesh = mc->GetMesh();
      if (!mesh) continue;
      const Engine::Mat4 &world = obj->GetTransform().GetWorldMatrix();
      for (const auto &vertex : mesh->GetVertices()) {
        if (budget <= 0) break;
        --budget;
        const Engine::Vec3 base{
            world.data[0] * vertex.position.x +
                world.data[4] * vertex.position.y +
                world.data[8] * vertex.position.z + world.data[12],
            world.data[1] * vertex.position.x +
                world.data[5] * vertex.position.y +
                world.data[9] * vertex.position.z + world.data[13],
            world.data[2] * vertex.position.x +
                world.data[6] * vertex.position.y +
                world.data[10] * vertex.position.z + world.data[14]};
        Engine::Vec3 normal{
            world.data[0] * vertex.normal.x +
                world.data[4] * vertex.normal.y +
                world.data[8] * vertex.normal.z,
            world.data[1] * vertex.normal.x +
                world.data[5] * vertex.normal.y +
                world.data[9] * vertex.normal.z,
            world.data[2] * vertex.normal.x +
                world.data[6] * vertex.normal.y +
                world.data[10] * vertex.normal.z};
        const float length = std::sqrt(normal.x * normal.x +
                                       normal.y * normal.y +
                                       normal.z * normal.z);
        if (length < 1e-5f) continue;
        const float scale = 0.2f / length;
        draw.Line(base,
                  Engine::Vec3{base.x + normal.x * scale,
                               base.y + normal.y * scale,
                               base.z + normal.z * scale},
                  color);
      }
    }
  }
  if ((m_ProductionOverlayMask & 512u) != 0) {
    // Per-vertex tangents (bit 9) and their bitangents (normal x tangent).
    // Vertices without authored tangent data are skipped instead of inventing
    // a direction: OBJ assets and some glTF files carry no TANGENT attribute.
    const Engine::Vec4 tangentColor =
        StyleOverlayColor({1.0f, 0.42f, 0.82f, 0.90f});
    const Engine::Vec4 bitangentColor =
        StyleOverlayColor({0.35f, 1.0f, 0.55f, 0.90f});
    int budget = 2000;
    for (GameObject *obj : meshObjects) {
      if (budget <= 0) break;
      if (!obj) continue;
      auto *mc = obj->GetComponent<MeshComponent>();
      if (!mc || !mc->m_Visible || !mc->HasMesh()) continue;
      const auto mesh = mc->GetMesh();
      if (!mesh) continue;
      const Engine::Mat4 &world = obj->GetTransform().GetWorldMatrix();
      const auto direction = [&world](const Engine::Vec3 &v) {
        return Engine::Vec3{
            world.data[0] * v.x + world.data[4] * v.y + world.data[8] * v.z,
            world.data[1] * v.x + world.data[5] * v.y + world.data[9] * v.z,
            world.data[2] * v.x + world.data[6] * v.y + world.data[10] * v.z};
      };
      for (const auto &vertex : mesh->GetVertices()) {
        if (budget <= 0) break;
        const Engine::Vec3 tangent = direction(Engine::Vec3{
            vertex.tangent.x, vertex.tangent.y, vertex.tangent.z});
        const float tangentLength = std::sqrt(
            tangent.x * tangent.x + tangent.y * tangent.y +
            tangent.z * tangent.z);
        if (tangentLength < 1e-5f) continue;
        --budget;
        const Engine::Vec3 base{
            world.data[0] * vertex.position.x +
                world.data[4] * vertex.position.y +
                world.data[8] * vertex.position.z + world.data[12],
            world.data[1] * vertex.position.x +
                world.data[5] * vertex.position.y +
                world.data[9] * vertex.position.z + world.data[13],
            world.data[2] * vertex.position.x +
                world.data[6] * vertex.position.y +
                world.data[10] * vertex.position.z + world.data[14]};
        const float tangentScale = 0.2f / tangentLength;
        draw.Line(base,
                  Engine::Vec3{base.x + tangent.x * tangentScale,
                               base.y + tangent.y * tangentScale,
                               base.z + tangent.z * tangentScale},
                  tangentColor);

        const Engine::Vec3 normal = direction(vertex.normal);
        const float normalLength = std::sqrt(
            normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
        if (normalLength < 1e-5f) continue;
        const Engine::Vec3 bitangent{
            (normal.y * tangent.z - normal.z * tangent.y) / tangentLength,
            (normal.z * tangent.x - normal.x * tangent.z) / tangentLength,
            (normal.x * tangent.y - normal.y * tangent.x) / tangentLength};
        draw.Line(base,
                  Engine::Vec3{base.x + bitangent.x * 0.2f,
                               base.y + bitangent.y * 0.2f,
                               base.z + bitangent.z * 0.2f},
                  bitangentColor);
      }
    }
  }
  if ((m_ProductionOverlayMask & 1024u) != 0) {
    // UV seams (bit 10): an edge shared by two or more triangles whose
    // texture coordinates disagree at either endpoint. Position-based keys
    // catch importers that duplicate vertices along a seam; boundary edges are
    // not seams, so a single triangle produces no lines. Seams sit exactly on
    // the mesh surface, so they draw without depth test instead of z-fighting
    // against the triangles that define them.
    const Engine::Vec4 color = StyleOverlayColor({1.0f, 0.80f, 0.28f, 0.95f});
    int budget = 2000;
    for (GameObject *obj : meshObjects) {
      if (budget <= 0) break;
      if (!obj) continue;
      auto *mc = obj->GetComponent<MeshComponent>();
      if (!mc || !mc->m_Visible || !mc->HasMesh()) continue;
      const auto mesh = mc->GetMesh();
      if (!mesh) continue;
      const auto &vertices = mesh->GetVertices();
      const auto &indices = mesh->GetIndices();
      if (vertices.empty() || indices.size() < 3) continue;
      const Engine::Mat4 &world = obj->GetTransform().GetWorldMatrix();

      struct Edge {
        Engine::Vec3 a{};
        Engine::Vec3 b{};
        Engine::Vec2 uvA{};
        Engine::Vec2 uvB{};
        bool seam = false;
      };
      std::map<std::array<long long, 6>, Edge> edges;
      const auto quantize = [](float value) {
        return static_cast<long long>(std::llround(value * 10000.0f));
      };
      const size_t scanCount = std::min(indices.size(), size_t{300000});
      for (size_t triangle = 0; triangle + 2 < scanCount; triangle += 3) {
        const uint32_t triangleIndices[3] = {indices[triangle],
                                             indices[triangle + 1],
                                             indices[triangle + 2]};
        if (triangleIndices[0] >= vertices.size() ||
            triangleIndices[1] >= vertices.size() ||
            triangleIndices[2] >= vertices.size())
          continue;
        for (int edgeIndex = 0; edgeIndex < 3; ++edgeIndex) {
          const uint32_t first = triangleIndices[edgeIndex];
          const uint32_t second = triangleIndices[(edgeIndex + 1) % 3];
          Engine::Vec3 a = vertices[first].position;
          Engine::Vec3 b = vertices[second].position;
          Engine::Vec2 uvA = vertices[first].texCoord;
          Engine::Vec2 uvB = vertices[second].texCoord;
          long long keys[2][3] = {{quantize(a.x), quantize(a.y), quantize(a.z)},
                                  {quantize(b.x), quantize(b.y), quantize(b.z)}};
          if (keys[0][0] == keys[1][0] && keys[0][1] == keys[1][1] &&
              keys[0][2] == keys[1][2])
            continue;
          bool reverse = false;
          for (int axis = 0; axis < 3; ++axis) {
            if (keys[0][axis] == keys[1][axis]) continue;
            reverse = keys[0][axis] > keys[1][axis];
            break;
          }
          if (reverse) {
            std::swap(a, b);
            std::swap(uvA, uvB);
            std::swap(keys[0], keys[1]);
          }
          const std::array<long long, 6> key{
              keys[0][0], keys[0][1], keys[0][2],
              keys[1][0], keys[1][1], keys[1][2]};
          const auto found = edges.find(key);
          if (found == edges.end()) {
            Edge record;
            record.a = a;
            record.b = b;
            record.uvA = uvA;
            record.uvB = uvB;
            edges.emplace(key, record);
          } else if (!found->second.seam) {
            const float deltaA = std::max(std::abs(uvA.x - found->second.uvA.x),
                                          std::abs(uvA.y - found->second.uvA.y));
            const float deltaB = std::max(std::abs(uvB.x - found->second.uvB.x),
                                          std::abs(uvB.y - found->second.uvB.y));
            if (deltaA > 1e-5f || deltaB > 1e-5f) found->second.seam = true;
          }
        }
      }
      for (const auto &entry : edges) {
        if (!entry.second.seam) continue;
        if (budget <= 0) break;
        --budget;
        const Engine::Vec3 &a = entry.second.a;
        const Engine::Vec3 &b = entry.second.b;
        draw.Line(
            Engine::Vec3{world.data[0] * a.x + world.data[4] * a.y +
                             world.data[8] * a.z + world.data[12],
                         world.data[1] * a.x + world.data[5] * a.y +
                             world.data[9] * a.z + world.data[13],
                         world.data[2] * a.x + world.data[6] * a.y +
                             world.data[10] * a.z + world.data[14]},
            Engine::Vec3{world.data[0] * b.x + world.data[4] * b.y +
                             world.data[8] * b.z + world.data[12],
                         world.data[1] * b.x + world.data[5] * b.y +
                             world.data[9] * b.z + world.data[13],
                         world.data[2] * b.x + world.data[6] * b.y +
                             world.data[10] * b.z + world.data[14]},
            color, 0.0f, false);
      }
    }
  }
  if ((m_ProductionOverlayMask & 2048u) != 0) {
    // Skeleton bones (bit 11): joint positions come from each SkinningComponent's
    // real current pose. Every bone is transformed from model space into world
    // space by its owning entity, so the overlay follows animation and hierarchy
    // instead of approximating a bind pose. A host without SkinningComponent
    // draws nothing - the mask bit never invents bones.
    const Engine::Vec4 boneColor =
        StyleOverlayColor({1.0f, 0.62f, 0.15f, 0.95f});
    const Engine::Vec4 jointColor =
        StyleOverlayColor({1.0f, 0.90f, 0.45f, 0.95f});
    int budget = 4000;
    for (GameObject *obj : scene.GetAllEntities()) {
      if (budget <= 0) break;
      if (!obj || !obj->IsActiveInHierarchy()) continue;
      auto *skin = obj->GetComponent<SkinningComponent>();
      if (!skin || !skin->IsVisible() || !skin->HasSkeleton()) continue;
      const auto skeleton = skin->GetSkeleton();
      if (!skeleton) continue;
      const auto &bones = skeleton->GetBones();
      if (bones.empty()) continue;
      const Engine::Mat4 &world = obj->GetTransform().GetWorldMatrix();
      std::vector<Engine::Vec3> joints;
      joints.reserve(bones.size());
      for (const auto &bone : bones) {
        const Engine::Mat4 &pose = bone.currentPoseMatrix;
        joints.push_back(Engine::Vec3{
            world.data[0] * pose.data[12] + world.data[4] * pose.data[13] +
                world.data[8] * pose.data[14] + world.data[12],
            world.data[1] * pose.data[12] + world.data[5] * pose.data[13] +
                world.data[9] * pose.data[14] + world.data[13],
            world.data[2] * pose.data[12] + world.data[6] * pose.data[13] +
                world.data[10] * pose.data[14] + world.data[14]});
      }
      for (size_t index = 0; index < bones.size(); ++index) {
        if (budget <= 0) break;
        const int32 parent = bones[index].parentIndex;
        if (parent >= 0 && static_cast<size_t>(parent) < joints.size()) {
          draw.Line(joints[static_cast<size_t>(parent)], joints[index],
                    boneColor);
          --budget;
        }
        if (budget < 3) break;
        const Engine::Vec3 &point = joints[index];
        const float joint = 0.04f;
        draw.Line(Engine::Vec3{point.x - joint, point.y, point.z},
                  Engine::Vec3{point.x + joint, point.y, point.z}, jointColor);
        draw.Line(Engine::Vec3{point.x, point.y - joint, point.z},
                  Engine::Vec3{point.x, point.y + joint, point.z}, jointColor);
        draw.Line(Engine::Vec3{point.x, point.y, point.z - joint},
                  Engine::Vec3{point.x, point.y, point.z + joint}, jointColor);
        budget -= 3;
      }
    }
  }
  if ((m_ProductionOverlayMask & 4096u) != 0) {
    // Vertex weights (bit 12): sample each visible SkinnedMesh's real
    // per-vertex bone weights and draw the maximum influence as a colored
    // cross (blue = unweighted, red = fully bound to one bone). A stride keeps
    // the whole mesh covered instead of clipping to the first N vertices on a
    // dense character. Vertices whose weights are all zero are skipped rather
    // than painted as unweighted.
    const int maxVertices = 4000;
    int budget = maxVertices * 3;
    for (GameObject *obj : scene.GetAllEntities()) {
      if (budget < 3) break;
      if (!obj || !obj->IsActiveInHierarchy()) continue;
      auto *skin = obj->GetComponent<SkinningComponent>();
      if (!skin || !skin->IsVisible() || !skin->HasSkinnedMesh()) continue;
      const auto mesh = skin->GetSkinnedMesh();
      if (!mesh) continue;
      const auto &vertices = mesh->GetVertices();
      if (vertices.empty()) continue;
      const Engine::Mat4 &world = obj->GetTransform().GetWorldMatrix();
      // v1.47: when a bone name is selected, keep only that bone's influence.
      // The skinned mesh may remap its slots through boneMapping; a slot that
      // resolves outside the skeleton is ignored rather than clamped.
      const bool filterBone = !m_ProductionWeightBoneName.empty();
      std::vector<uint8_t> slotMatches;
      if (filterBone) {
        const auto skeleton = skin->GetSkeleton();
        if (!skeleton) continue;
        const auto &bones = skeleton->GetBones();
        const auto &mapping = mesh->GetBoneMapping();
        const size_t slots = mapping.empty() ? bones.size() : mapping.size();
        slotMatches.assign(slots, 0);
        bool any = false;
        for (size_t slot = 0; slot < slots; ++slot) {
          const size_t boneIndex = mapping.empty()
                                       ? slot
                                       : static_cast<size_t>(mapping[slot]);
          if (boneIndex >= bones.size()) continue;
          if (bones[boneIndex].name == m_ProductionWeightBoneName) {
            slotMatches[slot] = 1;
            any = true;
          }
        }
        // A selected bone this skeleton does not own draws nothing; falling
        // back to max influence here would misreport the active filter.
        if (!any) continue;
      }
      const size_t stride =
          std::max<size_t>(1, (vertices.size() + maxVertices - 1) / maxVertices);
      for (size_t index = 0; index < vertices.size(); index += stride) {
        if (budget < 3) break;
        const auto &vertex = vertices[index];
        float weight;
        if (filterBone) {
          weight = 0.0f;
          for (int influence = 0; influence < 4; ++influence) {
            const auto slot = vertex.boneIndices[influence];
            if (slot < slotMatches.size() && slotMatches[slot] != 0)
              weight += vertex.boneWeights[influence];
          }
          weight = std::min(weight, 1.0f);
        } else {
          weight = std::max({vertex.boneWeights[0], vertex.boneWeights[1],
                             vertex.boneWeights[2], vertex.boneWeights[3]});
        }
        if (!(weight > 0.0f)) continue;
        const float localX = vertex.position.x;
        const float localY = vertex.position.y;
        const float localZ = vertex.position.z;
        const Engine::Vec3 point{
            world.data[0] * localX + world.data[4] * localY +
                world.data[8] * localZ + world.data[12],
            world.data[1] * localX + world.data[5] * localY +
                world.data[9] * localZ + world.data[13],
            world.data[2] * localX + world.data[6] * localY +
                world.data[10] * localZ + world.data[14]};
        const float t = std::min(weight, 1.0f);
        const Engine::Vec4 color = StyleOverlayColor(
            {0.20f + 0.80f * t, 0.55f - 0.25f * t, 1.0f - 0.75f * t, 0.95f});
        const float size = 0.02f;
        draw.Line(Engine::Vec3{point.x - size, point.y, point.z},
                  Engine::Vec3{point.x + size, point.y, point.z}, color);
        draw.Line(Engine::Vec3{point.x, point.y - size, point.z},
                  Engine::Vec3{point.x, point.y + size, point.z}, color);
        draw.Line(Engine::Vec3{point.x, point.y, point.z - size},
                  Engine::Vec3{point.x, point.y, point.z + size}, color);
        budget -= 3;
      }
    }
  }
  if ((m_ProductionOverlayMask & 128u) != 0) {
    // Parent/child relationship lines: one segment from each entity's world
    // origin to its parent's world origin. Muted so it reads as hierarchy
    // structure rather than a transform handle.
    const Engine::Vec4 color = StyleOverlayColor({0.62f, 0.64f, 0.70f, 0.80f});
    for (GameObject *obj : scene.GetAllEntities()) {
      if (!obj || !obj->IsActiveInHierarchy()) continue;
      GameObject *parent = obj->GetParent();
      if (!parent || !parent->IsActiveInHierarchy()) continue;
      const Engine::Mat4 &world = obj->GetTransform().GetWorldMatrix();
      const Engine::Mat4 &parentWorld =
          parent->GetTransform().GetWorldMatrix();
      draw.Line(
          Engine::Vec3{parentWorld.data[12], parentWorld.data[13],
                       parentWorld.data[14]},
          Engine::Vec3{world.data[12], world.data[13], world.data[14]},
          color);
    }
  }
  if ((m_ProductionOverlayMask & 256u) != 0) {
    // Empty-object markers: a small screen-constant axis cross at every
    // active entity that has no mesh, sprite, collider, light or camera. This
    // makes logic/anchor nodes visible without adding a fake renderable.
    const Engine::Vec4 color = StyleOverlayColor({0.78f, 0.64f, 1.0f, 0.90f});
    const EditorCamera *camera = m_Production3DCamera.get();
    const float viewportHeight =
        camera ? std::max(1.0f, camera->GetViewportHeight()) : 1.0f;
    const float fov =
        camera ? std::clamp(camera->GetFieldOfView(), 10.0f, 120.0f) : 60.0f;
    const float halfHeight =
        camera && camera->GetProjectionType() ==
                      CameraProjectionType::Orthographic
            ? camera->GetOrthographicSize()
            : 0.0f;
    const Engine::Vec3 cameraPosition =
        camera ? camera->GetPosition() : Engine::Vec3{0.0f, 0.0f, 0.0f};
    int budget = 4096;
    for (GameObject *obj : scene.GetAllEntities()) {
      if (budget <= 0) break;
      if (!obj || !obj->IsActiveInHierarchy()) continue;
      // The scene root / anonymous helper objects do not map to a projected
      // entity, so they never get a manipulation marker.
      if (obj->GetSceneEntityId() == 0) continue;
      auto *mesh = obj->GetComponent<MeshComponent>();
      auto *sprite = obj->GetComponent<SpriteComponent>();
      auto *collider = obj->GetComponent<ColliderComponent>();
      auto *light = obj->GetComponent<LightComponent>();
      auto *cameraComponent = obj->GetComponent<CameraComponent>();
      if ((mesh && mesh->HasMesh()) || sprite || collider || light ||
          cameraComponent) {
        continue;
      }
      --budget;
      const Engine::Mat4 &world = obj->GetTransform().GetWorldMatrix();
      const Engine::Vec3 origin{
          world.data[12], world.data[13], world.data[14]};
      const float distance =
          std::max(0.05f, Engine::Vec3::Length(origin - cameraPosition));
      const float worldPerPixel =
          !camera ? 0.01f
                  : camera->GetProjectionType() ==
                            CameraProjectionType::Orthographic
                        ? (2.0f * halfHeight) / viewportHeight
                        : (2.0f * distance *
                           std::tan(fov * 0.5f * 3.14159265359f / 180.0f)) /
                              viewportHeight;
      const float size =
          std::max(0.02f, worldPerPixel * 10.0f) * m_ProductionOverlayMarkerScale;
      draw.Line(Engine::Vec3{origin.x - size, origin.y, origin.z},
                Engine::Vec3{origin.x + size, origin.y, origin.z}, color, 0.0f,
                false);
      draw.Line(Engine::Vec3{origin.x, origin.y - size, origin.z},
                Engine::Vec3{origin.x, origin.y + size, origin.z}, color, 0.0f,
                false);
      draw.Line(Engine::Vec3{origin.x, origin.y, origin.z - size},
                Engine::Vec3{origin.x, origin.y, origin.z + size}, color, 0.0f,
                false);
    }
  }
  if ((m_ProductionOverlayMask & 2u) != 0) {
    const Engine::Vec4 color = StyleOverlayColor({0.25f, 0.80f, 1.0f, 0.95f});
    const auto drawWorldAabb =
        [&draw, &color](const Engine::Mat4 &world, float minX, float minY,
                        float minZ, float maxX, float maxY, float maxZ) {
          Engine::Vec3 corners[8];
          for (int corner = 0; corner < 8; ++corner) {
            const float lx = (corner & 1) ? maxX : minX;
            const float ly = (corner & 2) ? maxY : minY;
            const float lz = (corner & 4) ? maxZ : minZ;
            corners[corner] = Engine::Vec3{
                world.data[0] * lx + world.data[4] * ly +
                    world.data[8] * lz + world.data[12],
                world.data[1] * lx + world.data[5] * ly +
                    world.data[9] * lz + world.data[13],
                world.data[2] * lx + world.data[6] * ly +
                    world.data[10] * lz + world.data[14]};
          }
          static const int edges[12][2] = {
              {0, 1}, {1, 3}, {3, 2}, {2, 0}, {4, 5}, {5, 7},
              {7, 6}, {6, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
          for (const auto &edge : edges)
            draw.Line(corners[edge[0]], corners[edge[1]], color);
        };
    for (GameObject *obj : meshObjects) {
      if (!obj) continue;
      auto *mc = obj->GetComponent<MeshComponent>();
      if (!mc || !mc->m_Visible || !mc->HasMesh()) continue;
      const auto mesh = mc->GetMesh();
      if (!mesh || mesh->GetVertices().empty()) continue;
      float minX = std::numeric_limits<float>::max();
      float minY = std::numeric_limits<float>::max();
      float minZ = std::numeric_limits<float>::max();
      float maxX = std::numeric_limits<float>::lowest();
      float maxY = std::numeric_limits<float>::lowest();
      float maxZ = std::numeric_limits<float>::lowest();
      for (const auto &vertex : mesh->GetVertices()) {
        minX = std::min(minX, vertex.position.x);
        minY = std::min(minY, vertex.position.y);
        minZ = std::min(minZ, vertex.position.z);
        maxX = std::max(maxX, vertex.position.x);
        maxY = std::max(maxY, vertex.position.y);
        maxZ = std::max(maxZ, vertex.position.z);
      }
      const Engine::Mat4 &world = obj->GetTransform().GetWorldMatrix();
      drawWorldAabb(world, minX, minY, minZ, maxX, maxY, maxZ);
    }

    // Sprite renderers have no vertex buffer to measure, so their local
    // footprint is the unit quad the batch path draws. This closes the old
    // "bounds overlay only covers MeshComponent" gap for 2D entities.
    for (GameObject *obj : scene.GetAllEntities()) {
      if (!obj || !obj->IsActiveInHierarchy()) continue;
      auto *mesh = obj->GetComponent<MeshComponent>();
      if (mesh && mesh->m_Visible && mesh->HasMesh()) continue;
      auto *sprite = obj->GetComponent<SpriteComponent>();
      if (!sprite || !sprite->IsVisible()) continue;
      const Engine::Mat4 &world = obj->GetTransform().GetWorldMatrix();
      const float localX[4] = {-0.5f, 0.5f, 0.5f, -0.5f};
      const float localY[4] = {-0.5f, -0.5f, 0.5f, 0.5f};
      Engine::Vec3 corners[4];
      for (int corner = 0; corner < 4; ++corner) {
        const float lx = localX[corner];
        const float ly = localY[corner];
        corners[corner] = Engine::Vec3{
            world.data[0] * lx + world.data[4] * ly + world.data[12],
            world.data[1] * lx + world.data[5] * ly + world.data[13],
            world.data[2] * lx + world.data[6] * ly + world.data[14]};
      }
      for (int edge = 0; edge < 4; ++edge)
        draw.Line(corners[edge], corners[(edge + 1) % 4], color);
    }

    // Non-renderable components have no vertex buffer either. Camera, light
    // and collider bounds use the same editor proxy extents as the managed
    // SelectionBounds provider, so bit 2 no longer hides those entities while
    // it keeps reporting authored component metadata rather than a fake mesh.
    for (GameObject *obj : scene.GetAllEntities()) {
      if (!obj || !obj->IsActiveInHierarchy()) continue;
      auto *mesh = obj->GetComponent<MeshComponent>();
      if (mesh && mesh->m_Visible && mesh->HasMesh()) continue;
      auto *sprite = obj->GetComponent<SpriteComponent>();
      if (sprite && sprite->IsVisible()) continue;
      const Engine::Mat4 &world = obj->GetTransform().GetWorldMatrix();
      auto *collider = obj->GetComponent<ColliderComponent>();
      if (collider && collider->IsEnabled()) {
        const ColliderShape shape = collider->GetShape();
        if (shape == ColliderShape::Circle ||
            shape == ColliderShape::Sphere3D) {
          const float radius = std::abs(collider->GetRadius());
          if (std::isfinite(radius) && radius > 0.0f)
            drawWorldAabb(world, -radius, -radius, -radius, radius, radius,
                          radius);
        } else if (shape == ColliderShape::Capsule3D) {
          const float radius = std::abs(collider->GetRadius());
          const float halfHeight =
              std::abs(collider->GetCapsuleHeight()) * 0.5f;
          const float extentY = std::max(radius, halfHeight);
          if (std::isfinite(radius) && radius > 0.0f &&
              std::isfinite(extentY) && extentY > 0.0f)
            drawWorldAabb(world, -radius, -extentY, -radius, radius, extentY,
                          radius);
        } else if (shape == ColliderShape::Box3D) {
          const float hx = std::abs(collider->GetHalfExtentsX());
          const float hy = std::abs(collider->GetHalfExtentsY());
          const float hz = std::abs(collider->GetHalfExtentsZ());
          if (std::isfinite(hx) && std::isfinite(hy) && std::isfinite(hz) &&
              hx > 0.0f && hy > 0.0f && hz > 0.0f)
            drawWorldAabb(world, -hx, -hy, -hz, hx, hy, hz);
        } else {
          const float hx = std::abs(collider->GetHalfExtentsX());
          const float hy = std::abs(collider->GetHalfExtentsY());
          if (std::isfinite(hx) && std::isfinite(hy) && hx > 0.0f &&
              hy > 0.0f)
            drawWorldAabb(world, -hx, -hy, -hy, hx, hy, hy);
        }
        continue;
      }
      auto *camera = obj->GetComponent<CameraComponent>();
      if (camera && camera->IsEnabled()) {
        drawWorldAabb(world, -0.25f, -0.2f, -0.3f, 0.25f, 0.2f, 0.3f);
        continue;
      }
      auto *light = obj->GetComponent<LightComponent>();
      if (light && light->IsEnabled()) {
        drawWorldAabb(world, -0.25f, -0.25f, -0.25f, 0.25f, 0.25f, 0.25f);
      }
    }
  }
  if ((m_ProductionOverlayMask & 4u) != 0) {
    const Engine::Vec4 color = StyleOverlayColor({1.0f, 0.72f, 0.20f, 0.95f});
    for (GameObject *obj : scene.GetAllEntities()) {
      if (!obj || !obj->IsActiveInHierarchy()) continue;
      auto *collider = obj->GetComponent<ColliderComponent>();
      if (!collider || !collider->IsEnabled()) continue;
      const Engine::Mat4 &world = obj->GetTransform().GetWorldMatrix();
      const float sx = std::sqrt(world.data[0] * world.data[0] +
                                 world.data[1] * world.data[1] +
                                 world.data[2] * world.data[2]);
      const float sy = std::sqrt(world.data[4] * world.data[4] +
                                 world.data[5] * world.data[5] +
                                 world.data[6] * world.data[6]);
      const Engine::Vec3 center{world.data[12], world.data[13],
                                world.data[14]};
      const ColliderShape shape = collider->GetShape();
      if (shape == ColliderShape::Circle) {
        const int segments = 24;
        const float radius = collider->GetRadius() * 0.5f * (sx + sy);
        Engine::Vec3 previous{};
        for (int i = 0; i <= segments; ++i) {
          const float angle = 6.28318530718f * i / segments;
          const Engine::Vec3 point{
              center.x + std::cos(angle) * radius,
              center.y + std::sin(angle) * radius, center.z};
          if (i > 0) draw.Line(previous, point, color);
          previous = point;
        }
      } else if (shape == ColliderShape::Sphere3D) {
        const float radius = collider->GetRadius() * 0.5f * (sx + sy);
        if (std::isfinite(radius) && radius > 0.0f)
          draw.WireSphere(center, radius, color);
      } else if (shape == ColliderShape::Box3D) {
        const float hx = std::abs(collider->GetHalfExtentsX());
        const float hy = std::abs(collider->GetHalfExtentsY());
        const float hz = std::abs(collider->GetHalfExtentsZ());
        if (std::isfinite(hx) && std::isfinite(hy) && std::isfinite(hz) &&
            hx > 0.0f && hy > 0.0f && hz > 0.0f) {
          Engine::Vec3 corners[8];
          for (int corner = 0; corner < 8; ++corner) {
            const float lx = (corner & 1) ? hx : -hx;
            const float ly = (corner & 2) ? hy : -hy;
            const float lz = (corner & 4) ? hz : -hz;
            corners[corner] = Engine::Vec3{
                world.data[0] * lx + world.data[4] * ly +
                    world.data[8] * lz + world.data[12],
                world.data[1] * lx + world.data[5] * ly +
                    world.data[9] * lz + world.data[13],
                world.data[2] * lx + world.data[6] * ly +
                    world.data[10] * lz + world.data[14]};
          }
          static constexpr int kEdges[12][2] = {
              {0, 1}, {1, 3}, {3, 2}, {2, 0}, {4, 5}, {5, 7},
              {7, 6}, {6, 4}, {0, 4}, {1, 5}, {3, 7}, {2, 6}};
          for (const auto& edge : kEdges)
            draw.Line(corners[edge[0]], corners[edge[1]], color);
        }
      } else if (shape == ColliderShape::Capsule3D) {
        const Engine::Vec3 axisRaw{world.data[4], world.data[5], world.data[6]};
        const Engine::Vec3 xRaw{world.data[0], world.data[1], world.data[2]};
        const Engine::Vec3 zRaw{world.data[8], world.data[9], world.data[10]};
        const auto normalizeOr = [](const Engine::Vec3& v,
                                     const Engine::Vec3& fallback) {
          const float len = Engine::Vec3::Length(v);
          return len > 1e-6f ? v * (1.0f / len) : fallback;
        };
        const Engine::Vec3 axis =
            normalizeOr(axisRaw, Engine::Vec3{0.0f, 1.0f, 0.0f});
        const Engine::Vec3 basisX = normalizeOr(xRaw, Engine::Vec3{1.0f, 0.0f, 0.0f});
        const Engine::Vec3 basisZ = normalizeOr(zRaw, Engine::Vec3{0.0f, 0.0f, 1.0f});
        const float radius = std::abs(collider->GetRadius()) * 0.5f * (sx + sy);
        const float halfStraight =
            std::max(0.0f, std::abs(collider->GetCapsuleHeight()) * 0.5f * sy -
                               radius);
        if (std::isfinite(radius) && radius > 0.0f) {
          const Engine::Vec3 topCenter = center + axis * halfStraight;
          const Engine::Vec3 bottomCenter = center - axis * halfStraight;
          const int segments = 16;
          Engine::Vec3 topPoints[16];
          Engine::Vec3 bottomPoints[16];
          for (int i = 0; i < segments; ++i) {
            const float angle = 6.28318530718f * i / segments;
            const Engine::Vec3 radial = basisX * std::cos(angle) +
                                        basisZ * std::sin(angle);
            topPoints[i] = topCenter + radial * radius;
            bottomPoints[i] = bottomCenter + radial * radius;
          }
          for (int i = 0; i < segments; ++i) {
            const int next = (i + 1) % segments;
            draw.Line(topPoints[i], topPoints[next], color);
            draw.Line(bottomPoints[i], bottomPoints[next], color);
            if (i % 4 == 0) draw.Line(bottomPoints[i], topPoints[i], color);
          }
          draw.WireSphere(topCenter, radius, color);
          draw.WireSphere(bottomCenter, radius, color);
        }
      } else {
        const float hx = collider->GetHalfExtentsX() * sx;
        const float hy = collider->GetHalfExtentsY() * sy;
        const Engine::Vec3 p0{center.x - hx, center.y - hy, center.z};
        const Engine::Vec3 p1{center.x + hx, center.y - hy, center.z};
        const Engine::Vec3 p2{center.x + hx, center.y + hy, center.z};
        const Engine::Vec3 p3{center.x - hx, center.y + hy, center.z};
        draw.Line(p0, p1, color);
        draw.Line(p1, p2, color);
        draw.Line(p2, p3, color);
        draw.Line(p3, p0, color);
      }
    }
  }

  // bit13: light probe influence spheres. Baked probes draw in the accent
  // color; probes without a capture stay muted so the overlay never implies
  // a bake that did not happen.
  if ((m_ProductionOverlayMask & 8192u) != 0) {
    const Engine::Vec4 bakedColor =
        StyleOverlayColor({1.0f, 0.62f, 0.25f, 0.95f});
    const Engine::Vec4 unbakedColor =
        StyleOverlayColor({0.55f, 0.55f, 0.60f, 0.85f});
    for (GameObject *obj : scene.GetAllEntities()) {
      if (!obj || !obj->IsActiveInHierarchy()) continue;
      auto *probe = obj->GetComponent<LightProbeComponent>();
      if (!probe || !probe->Enabled) continue;
      const Engine::Mat4 &world = obj->GetTransform().GetWorldMatrix();
      const Engine::Vec3 center{world.data[12], world.data[13],
                                world.data[14]};
      draw.WireSphere(center, std::max(0.01f, probe->Range),
                      ProductionLightProbeBaked(obj->GetSceneEntityId())
                          ? bakedColor
                          : unbakedColor);
    }
  }

  // bit14: navmesh walkable boundary + last found path.
  if ((m_ProductionOverlayMask & 16384u) != 0 && m_NavMesh.built) {
    const Engine::Vec4 walkColor =
        StyleOverlayColor({0.35f, 0.85f, 0.45f, 0.90f});
    const float cs = m_NavMesh.cellSize;
    const float maxStep = m_NavMesh.agentHeight * 0.6f;
    int budget = 20000;
    // A neighbor continues this level when it holds a level within the
    // step allowance of `y` (same connectivity the pathfinder uses).
    auto continuesAt = [this, maxStep](int32_t cx, int32_t cz, float y) {
      if (cx < 0 || cz < 0 || cx >= m_NavMesh.cellsX ||
          cz >= m_NavMesh.cellsZ)
        return false;
      const size_t index = static_cast<size_t>(cz) *
                               static_cast<size_t>(m_NavMesh.cellsX) +
                           static_cast<size_t>(cx);
      if (index >= m_NavMesh.cellLevels.size()) return false;
      for (float level : m_NavMesh.cellLevels[index])
        if (std::abs(level - y) <= maxStep) return true;
      return false;
    };
    for (int32_t cz = 0; cz < m_NavMesh.cellsZ && budget > 0; ++cz) {
      for (int32_t cx = 0; cx < m_NavMesh.cellsX && budget > 0; ++cx) {
        const size_t cell = static_cast<size_t>(cz) *
                                static_cast<size_t>(m_NavMesh.cellsX) +
                            static_cast<size_t>(cx);
        if (cell >= m_NavMesh.cellLevels.size()) continue;
        const float x0 = m_NavMesh.originX + cx * cs;
        const float z0 = m_NavMesh.originZ + cz * cs;
        const float x1 = x0 + cs;
        const float z1 = z0 + cs;
        for (float level : m_NavMesh.cellLevels[cell]) {
          const float y = level + 0.03f;
          auto edge = [&](float ax, float az, float bx, float bz) {
            if (budget <= 0) return;
            --budget;
            draw.Line({ax, y, az}, {bx, y, bz}, walkColor);
          };
          if (!continuesAt(cx, cz - 1, level)) edge(x0, z0, x1, z0);
          if (!continuesAt(cx, cz + 1, level)) edge(x0, z1, x1, z1);
          if (!continuesAt(cx - 1, cz, level)) edge(x0, z0, x0, z1);
          if (!continuesAt(cx + 1, cz, level)) edge(x1, z0, x1, z1);
          if (budget <= 0) break;
        }
      }
    }
    const Engine::Vec4 pathColor =
        StyleOverlayColor({1.0f, 0.62f, 0.25f, 0.95f});
    for (size_t i = 1; i < m_NavMesh.lastPath.size(); ++i) {
      const auto& a = m_NavMesh.lastPath[i - 1];
      const auto& b = m_NavMesh.lastPath[i];
      draw.Line({a.x, a.y + 0.06f, a.z}, {b.x, b.y + 0.06f, b.z}, pathColor);
    }
  }

  // bit3: camera body + four-edge frustum.
  if ((m_ProductionOverlayMask & 8u) != 0) {
    const Engine::Vec4 color = StyleOverlayColor({0.35f, 0.85f, 1.0f, 0.95f});
    for (GameObject *obj : scene.GetAllEntities()) {
      if (!obj || !obj->IsActiveInHierarchy()) continue;
      auto *camera = obj->GetComponent<CameraComponent>();
      if (!camera || !camera->IsEnabled()) continue;
      auto &transform = obj->GetTransform();
      const auto &world = transform.GetWorldMatrix();
      const Engine::Vec3 pos{world.data[12], world.data[13], world.data[14]};
      const Engine::Vec3 forward = Engine::Vec3::Normalize(transform.GetForward());
      const Engine::Vec3 right = Engine::Vec3::Normalize(transform.GetRight());
      const Engine::Vec3 up = Engine::Vec3::Normalize(transform.GetUp());
      if (Engine::Vec3::LengthSq(forward) < 1e-6f ||
          Engine::Vec3::LengthSq(right) < 1e-6f ||
          Engine::Vec3::LengthSq(up) < 1e-6f)
        continue;

      // The Camera component owns the real clip planes and field of view; the
      // overlay used to draw a fixed 0.35/4.0/60 frustum that lied about the
      // authored camera. Fall back to conservative values only when the
      // component fields are somehow still invalid.
      float nearPlane = camera->GetNearPlane();
      float farPlane = camera->GetFarPlane();
      float halfFov = camera->GetFieldOfView() * 0.5f;
      if (!std::isfinite(nearPlane) || nearPlane <= 0.0f) nearPlane = 0.1f;
      if (!std::isfinite(farPlane) || farPlane <= nearPlane) farPlane = nearPlane + 0.1f;
      if (!std::isfinite(halfFov)) halfFov = 30.0f;
      halfFov = std::clamp(halfFov, 0.5f, 89.5f);
      // The component-owned viewport is the only aspect data the editor
      // projection already carries. Prefer it over the old fixed 1.6 so the
      // drawn frustum matches a 16:9 or custom camera rectangle.
      float aspect = 1.6f;
      {
        float viewportX = 0.f;
        float viewportY = 0.f;
        float viewportW = 0.f;
        float viewportH = 0.f;
        if (std::sscanf(camera->GetViewport().c_str(), "%f %f %f %f",
                        &viewportX, &viewportY, &viewportW, &viewportH) == 4 &&
            viewportW > 1.f && viewportH > 1.f) {
          aspect = viewportW / viewportH;
        }
      }
      const float tanHalfFov = std::tan(halfFov * 3.14159265358979323846f / 180.0f);
      const float halfNear = tanHalfFov * nearPlane;
      const float halfFar = tanHalfFov * farPlane;
      const float kAspect = aspect;
      const Engine::Vec3 nearCentre = pos + forward * nearPlane;
      const Engine::Vec3 farCentre = pos + forward * farPlane;
      const float xs[4] = {-1.f, 1.f, 1.f, -1.f};
      const float ys[4] = {-1.f, -1.f, 1.f, 1.f};
      Engine::Vec3 nearCorners[4];
      Engine::Vec3 farCorners[4];
      for (int i = 0; i < 4; ++i) {
        nearCorners[i] = nearCentre + right * (xs[i] * halfNear * kAspect) +
                         up * (ys[i] * halfNear);
        farCorners[i] = farCentre + right * (xs[i] * halfFar * kAspect) +
                        up * (ys[i] * halfFar);
      }
      for (int i = 0; i < 4; ++i) {
        draw.Line(nearCorners[i], nearCorners[(i + 1) % 4], color);
        draw.Line(farCorners[i], farCorners[(i + 1) % 4], color);
        draw.Line(pos, nearCorners[i], color);
        draw.Line(nearCorners[i], farCorners[i], color);
      }
      draw.Line(pos - right * (0.22f * m_ProductionOverlayMarkerScale),
                pos + right * (0.22f * m_ProductionOverlayMarkerScale), color);
      draw.Line(pos - up * (0.22f * m_ProductionOverlayMarkerScale),
                pos + up * (0.22f * m_ProductionOverlayMarkerScale), color);
      draw.Line(pos, pos + forward * (0.7f * m_ProductionOverlayMarkerScale),
                color);
    }
  }

  // bit4: directional rays or point-light radius rings.
  if ((m_ProductionOverlayMask & 16u) != 0) {
    for (GameObject *obj : scene.GetAllEntities()) {
      if (!obj || !obj->IsActiveInHierarchy()) continue;
      auto *light = obj->GetComponent<LightComponent>();
      if (!light || !light->IsEnabled()) continue;
      auto &transform = obj->GetTransform();
      const auto &world = transform.GetWorldMatrix();
      const Engine::Vec3 pos{world.data[12], world.data[13], world.data[14]};
      const Engine::Vec3 forward = Engine::Vec3::Normalize(transform.GetForward());
      const Engine::Vec4 tint = StyleOverlayColor({
          std::clamp(light->Color.x, 0.0f, 1.0f),
          std::clamp(light->Color.y, 0.0f, 1.0f),
          std::clamp(light->Color.z, 0.0f, 1.0f), 0.95f});
      const Engine::Vec4 crossColor =
          StyleOverlayColor({1.0f, 0.82f, 0.25f, 0.95f});
      const float kCross = 0.25f * m_ProductionOverlayMarkerScale;
      draw.Line(pos + Engine::Vec3{-kCross, 0, 0},
                pos + Engine::Vec3{kCross, 0, 0}, crossColor);
      draw.Line(pos + Engine::Vec3{0, -kCross, 0},
                pos + Engine::Vec3{0, kCross, 0}, crossColor);
      draw.Line(pos + Engine::Vec3{0, 0, -kCross},
                pos + Engine::Vec3{0, 0, kCross}, crossColor);

      if (light->Type == LightType::Directional) {
        const Engine::Vec3 right = Engine::Vec3::Normalize(transform.GetRight());
        const Engine::Vec3 up = Engine::Vec3::Normalize(transform.GetUp());
        for (int i = -1; i <= 1; ++i) {
          for (int j = -1; j <= 1; ++j) {
            const Engine::Vec3 origin =
                pos + right * (i * 0.45f) + up * (j * 0.45f);
            const Engine::Vec3 tip = origin + forward * 2.2f;
            draw.Line(origin, tip, tint);
            draw.Line(tip, tip - forward * 0.35f + right * 0.18f, tint);
            draw.Line(tip, tip - forward * 0.35f - right * 0.18f, tint);
          }
        }
      } else {
        const float radius = std::max(light->Radius, 0.25f);
        constexpr int kSegments = 24;
        for (int plane = 0; plane < 3; ++plane) {
          Engine::Vec3 previous{};
          for (int i = 0; i <= kSegments; ++i) {
            const float angle = 6.28318530718f * i / kSegments;
            const float c = std::cos(angle) * radius;
            const float s = std::sin(angle) * radius;
            Engine::Vec3 point = pos;
            if (plane == 0) point = pos + Engine::Vec3{c, s, 0};
            else if (plane == 1) point = pos + Engine::Vec3{c, 0, s};
            else point = pos + Engine::Vec3{0, c, s};
            if (i > 0) draw.Line(previous, point, tint);
            previous = point;
          }
        }
      }
    }
  }
}

void Application::RenderProductionSelectionGizmo(
    Engine::Rendering::DebugDraw::DebugDraw &draw, const Scene &scene) {
  if (!m_Production3DCamera)
    return;
  // A selected object gets the screen-space handle in the 2D sprite camera;
  // the 3D triad is the empty-selection origin indicator.
  if (m_SelectionHighlightCount > 0)
    return;
  if ((m_ProductionOverlayMask & 1u) == 0)
    return;

  const auto *camera = m_Production3DCamera.get();
  const float viewportHeight = std::max(1.0f, camera->GetViewportHeight());
  const float fov = std::clamp(camera->GetFieldOfView(), 10.0f, 120.0f);
  const float halfHeight = camera->GetProjectionType() ==
                                   CameraProjectionType::Orthographic
                               ? camera->GetOrthographicSize()
                               : 0.0f;

  const Engine::Vec4 xColor = StyleOverlayColor({0.92f, 0.28f, 0.28f, 1.0f});
  const Engine::Vec4 yColor = StyleOverlayColor({0.30f, 0.86f, 0.46f, 1.0f});
  const Engine::Vec4 zColor = StyleOverlayColor({0.28f, 0.52f, 1.0f, 1.0f});
  const Engine::Vec4 centerColor =
      StyleOverlayColor({1.0f, 0.72f, 0.18f, 0.95f});
  const Engine::Quat identity{0.0f, 0.0f, 0.0f, 1.0f};

  (void)scene;
  {
    const Engine::Vec3 origin{0.0f, 0.0f, 0.0f};
    const float distance =
        std::max(0.05f, Engine::Vec3::Length(origin - camera->GetPosition()));
    const float worldPerPixel =
        camera->GetProjectionType() == CameraProjectionType::Orthographic
            ? (2.0f * halfHeight) / viewportHeight
            : (2.0f * distance * std::tan(fov * 0.5f * 3.14159265359f / 180.0f)) /
                  viewportHeight;
    const float length =
        std::max(0.05f, worldPerPixel * 82.0f) *
        m_ProductionOverlayMarkerScale;

    const Engine::Vec3 xAxis{origin.x + length, origin.y, origin.z};
    const Engine::Vec3 yAxis{origin.x, origin.y + length, origin.z};
    const Engine::Vec3 zAxis{origin.x, origin.y, origin.z + length};
    draw.Line(origin, xAxis, xColor, 0.0f, false);
    draw.Line(origin, yAxis, yColor, 0.0f, false);
    draw.Line(origin, zAxis, zColor, 0.0f, false);

    const auto arrow = [&](const Engine::Vec3 &tip, const Engine::Vec3 &back,
                           const Engine::Vec3 &side, const Engine::Vec4 &color) {
      const Engine::Vec3 base = tip + back * (length * 0.16f);
      const Engine::Vec3 a = base + side * (length * 0.055f);
      const Engine::Vec3 b = base - side * (length * 0.055f);
      const Engine::Vec3 c = base + Engine::Vec3{side.y, side.z, side.x} *
                                      (length * 0.055f);
      draw.Line(tip, a, color, 0.0f, false);
      draw.Line(tip, b, color, 0.0f, false);
      draw.Line(tip, c, color, 0.0f, false);
      draw.Line(a, b, color, 0.0f, false);
      draw.Line(b, c, color, 0.0f, false);
      draw.Line(c, a, color, 0.0f, false);
    };
    arrow(xAxis, Engine::Vec3{-1.0f, 0.0f, 0.0f}, Engine::Vec3{0.0f, 1.0f, 0.0f}, xColor);
    arrow(yAxis, Engine::Vec3{0.0f, -1.0f, 0.0f}, Engine::Vec3{1.0f, 0.0f, 0.0f}, yColor);
    arrow(zAxis, Engine::Vec3{0.0f, 0.0f, -1.0f}, Engine::Vec3{1.0f, 0.0f, 0.0f}, zColor);

    // Plane handles: XY, XZ and YZ near the origin.
    const float plane = length * 0.34f;
    const Engine::Vec3 px{origin.x + plane, origin.y, origin.z};
    const Engine::Vec3 py{origin.x, origin.y + plane, origin.z};
    const Engine::Vec3 pz{origin.x, origin.y, origin.z + plane};
    const Engine::Vec4 planeColor{0.80f, 0.84f, 0.92f, 0.32f};
    const Engine::Vec3 xy = origin + Engine::Vec3{plane, plane, 0.0f};
    draw.Line(px, xy, planeColor, 0.0f, false);
    draw.Line(py, xy, planeColor, 0.0f, false);
    const Engine::Vec3 xz = origin + Engine::Vec3{plane, 0.0f, plane};
    draw.Line(px, xz, planeColor, 0.0f, false);
    draw.Line(pz, xz, planeColor, 0.0f, false);
    const Engine::Vec3 yz = origin + Engine::Vec3{0.0f, plane, plane};
    draw.Line(py, yz, planeColor, 0.0f, false);
    draw.Line(pz, yz, planeColor, 0.0f, false);

    const Engine::Vec3 half{length * 0.035f, length * 0.035f, length * 0.035f};
    draw.WireBox(origin, half, identity, centerColor, 0.0f, false);
  }
}

bool Application::RenderProduction3DFrame(IRenderContext &context, Scene &scene,
                                         uint32_t targetWidth,
                                         uint32_t targetHeight,
                                         float32 deltaSeconds,
                                         bool drawEditorOverlays,
                                         EditorCamera *cameraOverride,
                                         bool advanceParticles,
                                         int32_t viewportX, int32_t viewportY,
                                         uint32_t viewportWidth,
                                         uint32_t viewportHeight) {
  m_Production3DRenderableCount = 0;
  m_LastProductionUsedRenderGraph = false;
  m_LastProductionAOPostRan = false;

  // Resources first: InitProduction3DRenderResources creates
  // m_Production3DCamera, so selecting the active camera before it
  // would spuriously fail the first frame for hosts that never call
  // InitProduction3DRenderResources explicitly (native fixtures;
  // EngineHost pre-initializes and simply skips via the ready flag).
  if (!m_Production3DRenderReady && !InitProduction3DRenderResources(context)) {
    return false;
  }

  EditorCamera *activeCamera =
      cameraOverride ? cameraOverride : m_Production3DCamera.get();
  if (!activeCamera) return false;

  // Hi-Z queries are only valid against the full-frame main-camera
  // pyramid; override/pane frames suppress them for this frame.
  m_ProductionHiZSuppressed =
      cameraOverride != nullptr || viewportWidth > 0;

  if (m_ProductionHiZEnabled && m_Production3DMeshRenderer &&
      !m_ProductionHiZCallbackInstalled) {
    m_Production3DMeshRenderer->SetHiZOcclusionTest(
        [this](const MeshRenderer::HiZOcclusionInput& in) {
          return ProductionHiZOccluded(in.nearestForwardDepth, in.ndcMinX,
                                       in.ndcMinY, in.ndcMaxX, in.ndcMaxY);
        });
    m_ProductionHiZCallbackInstalled = true;
  }
  if (targetWidth == 0 || targetHeight == 0) {
    return false;
  }

  const auto objects = scene.GetAllEntities();
  std::vector<GameObject *> meshObjects;
  for (GameObject *obj : objects) {
    if (!obj || !obj->IsActiveInHierarchy()) continue;
    auto *mc = obj->GetComponent<MeshComponent>();
    if (mc && mc->m_Visible && mc->HasMesh()) {
      meshObjects.push_back(obj);
    }
  }

  // ???? 2. ??????????????? 3D ??????????
  if (!cameraOverride) {
    activeCamera->SetViewportSize(
        static_cast<float>(targetWidth), static_cast<float>(targetHeight));
    activeCamera->SetExternalInput(m_ProductionCameraInput);
    activeCamera->SetActive(true);
    activeCamera->ProcessInput(deltaSeconds);
    activeCamera->OnUpdate(deltaSeconds);
    m_ProductionCameraInput.mouseDeltaX = 0.0f;
    m_ProductionCameraInput.mouseDeltaY = 0.0f;
    m_ProductionCameraInput.mouseWheel = 0.0f;
  }

  const Mat4 viewMat =
      *reinterpret_cast<const Mat4 *>(activeCamera->GetViewMatrixPtr());
  const Mat4 projMat =
      *reinterpret_cast<const Mat4 *>(activeCamera->GetProjectionMatrixPtr());

  // 9.337/9.341/9.342: production GPU particles step once per host frame
  // (caller gates secondary panes and the Game View pass via advanceParticles)
  // after the current frame's scene depth exists so compute depth collision
  // samples this frame's depth texture with the frame camera. Every 2D frame
  // (main, pane, camera override) renders the current state with its own
  // camera and viewport rectangle.
  const auto advanceProductionParticles = [&](bool useSceneDepth) {
    if (!advanceParticles || !m_ProductionParticlesEnabled ||
        !m_ProductionParticles || !m_ProductionParticles->IsValid())
      return;
    if (useSceneDepth && m_ProductionRenderTargetDepthTexture != 0) {
      if (!m_ProductionParticleDepthView ||
          m_ProductionParticleDepthViewId !=
              m_ProductionRenderTargetDepthTexture) {
        auto view = std::make_shared<RHI::GL46Texture>();
        view->SetGLHandle(m_ProductionRenderTargetDepthTexture);
        view->SetTarget(GL_TEXTURE_2D);
        view->SetSize(targetWidth, targetHeight,
                      RHI::Format::D24_UNorm_S8_UInt);
        m_ProductionParticleDepthView = std::move(view);
        m_ProductionParticleDepthViewId =
            m_ProductionRenderTargetDepthTexture;
      }
      Mat4 particleViewProj;
      Mat4Multiply(projMat, viewMat, particleViewProj);
      m_ProductionParticles->SetDepthCollision(
          m_ProductionParticleDepthView.get(), particleViewProj, true);
    } else {
      m_ProductionParticles->ClearDepthCollision();
    }
    m_ProductionParticles->Update(deltaSeconds);
  };
  const auto renderProductionParticles = [&]() {
    if (!m_ProductionParticlesEnabled || !m_ProductionParticles ||
        !m_ProductionParticles->IsValid())
      return;
    Mat4 particleViewProj;
    Mat4Multiply(projMat, viewMat, particleViewProj);
    const int32_t vpX = viewportWidth > 0 ? viewportX : 0;
    const int32_t vpY = viewportHeight > 0 ? viewportY : 0;
    const uint32_t vpW = viewportWidth > 0 ? viewportWidth : targetWidth;
    const uint32_t vpH = viewportHeight > 0 ? viewportHeight : targetHeight;
    RenderProductionParticles(particleViewProj, vpX, vpY, vpW, vpH);
  };

  // TAA jitter (9.282): sub-pixel projection offset applied ONLY to the
  // visible mesh pass; picking, Hi-Z and gizmos keep the pristine
  // projection. Skipped on the first frame (no history to compensate).
  Mat4 meshProjMat = projMat;
  if (m_ProductionTaaEnabled && m_ProductionTaaHistoryValid) {
    float jitterX = 0.0f;
    float jitterY = 0.0f;
    Rendering::GetJitterOffset(static_cast<uint32>(m_FrameCount), targetWidth,
                               targetHeight, jitterX, jitterY);
    meshProjMat.data[12] += jitterX;
    meshProjMat.data[13] += jitterY;
  }

  // TAA reprojection inputs (9.296/9.297): previous frame's ACTUAL
  // rendered projection (jittered when TAA was on), captured before this
  // frame overwrites it. Depth reconstruction must match the projection
  // that produced the depth buffer.
  const Mat4 prevViewMat = m_PrevViewMat;
  const Mat4 prevProjMat = m_PrevProjMat;
  const bool prevMatricesValid = m_PrevMatricesValid;
  m_PrevViewMat = viewMat;
  m_PrevProjMat = meshProjMat;
  m_PrevMatricesValid = true;

  // UNJITTERED pair for the velocity pass (9.310): jitter must never
  // leak into velocity or static objects would appear to move.
  const Mat4 prevUnjitteredViewMat = m_PrevUnjitteredViewMat;
  const Mat4 prevUnjitteredProjMat = m_PrevUnjitteredProjMat;
  const bool prevUnjitteredValid = m_PrevUnjitteredValid;
  m_PrevUnjitteredViewMat = viewMat;
  m_PrevUnjitteredProjMat = projMat;
  m_PrevUnjitteredValid = true;

  // C5-1: DebugDraw BeginFrame before scene geometry
  if (drawEditorOverlays && m_ProductionDebugDrawReady && m_ProductionDebugDraw) {
    Engine::Rendering::DebugDraw::View dbgView{};
    Mat4Multiply(projMat, viewMat, dbgView.viewProjection);
    m_ProductionDebugDraw->BeginFrame(dbgView, 0.016f);
    // C5-2: production coordinate axes via T-5
    // The procedural backdrop owns the grid when its shader is available;
    // the DebugDraw grid remains a fail-soft fallback for old contexts.
    if (!m_ViewportGridShaderReady)
      RenderProductionGrid(*m_ProductionDebugDraw);
    RenderProductionOverlays(*m_ProductionDebugDraw, meshObjects, scene);
    RenderProductionSelectionGizmo(*m_ProductionDebugDraw, scene);
    if (m_ProductionDebugDrawCallback) {
      m_ProductionDebugDrawCallback(*m_ProductionDebugDraw);
    }
    // Physics debug segments buffered by the adapters during
    // RuntimeTick replay inside this frame window (9.256).
    if (m_PhysicsDebugDraw2DAdapter) {
      m_PhysicsDebugDraw2DAdapter->ReplayBuffered(*m_ProductionDebugDraw);
    }
    if (m_PhysicsDebugDraw3DAdapter) {
      m_PhysicsDebugDraw3DAdapter->ReplayBuffered(*m_ProductionDebugDraw);
    }
  }

  if (meshObjects.empty()) {
    // clear-only mesh path when there is no 3D mesh; GPU particles are
    // independent of scene meshes and still render/update in this frame.
    if (drawEditorOverlays && m_ProductionDebugDrawReady && m_ProductionDebugDraw) {
      m_ProductionDebugDraw->EndFrame();
    }
    advanceProductionParticles(/*useSceneDepth=*/false);
    renderProductionParticles();
    m_Production3DRenderableCount = 0;
    return true;
  }

  // v1.50: feed baked probe captures to the production renderer so the lit
  // shader blends the nearest probe by smooth range falloff (weight 0 when
  // nothing is baked, which keeps ambient/IBL untouched).
  {
    std::vector<MeshRenderer::LightProbeCapture> captures;
    for (GameObject *obj : scene.GetAllEntities()) {
      if (!obj) continue;
      auto *probe = obj->GetComponent<LightProbeComponent>();
      if (!probe || !probe->Enabled) continue;
      const auto it = m_LightProbeBakes.find(obj->GetSceneEntityId());
      if (it == m_LightProbeBakes.end() || it->second.colorTex == 0)
        continue;
      const auto &world = obj->GetTransform().GetWorldMatrix();
      captures.push_back(MeshRenderer::LightProbeCapture{
          Vec3{world.data[12], world.data[13], world.data[14]}, probe->Range,
          it->second.colorTex});
    }
    m_Production3DMeshRenderer->SetLightProbes(captures);
  }

  // MSAA / render scale: render the mesh pass into an offscreen target
  // (multisampled when MSAA > 0, single-sample when only render scale
  // differs), then resolve color+depth back before AO/overlays. Zero
  // (creation failed or neither feature active) keeps the direct path.
  // Render scale applies only in full-frame mode (pane/viewport-rect
  // mode keeps 1.0 so pane rects stay in presentation pixels). The
  // presentation target and camera aspect are untouched (uniform scale
  // preserves aspect).
  m_ActiveRenderWidth = 0;
  m_ActiveRenderHeight = 0;
  uint32_t renderWidth = targetWidth;
  uint32_t renderHeight = targetHeight;
  if (viewportWidth == 0 && m_RenderScale != 1.0f) {
    ScaledRenderSize(targetWidth, targetHeight, m_RenderScale, &renderWidth,
                     &renderHeight);
    if (renderWidth != targetWidth || renderHeight != targetHeight) {
      m_ActiveRenderWidth = renderWidth;
      m_ActiveRenderHeight = renderHeight;
    }
  }
  const uint32_t msaaFbo = EnsureProductionMsaaTarget(renderWidth, renderHeight);

  // P4-E Gate B: RenderGraph production path vs Direct Renderer.
  // Default: Direct Renderer (unchanged behavior).
  bool usedRenderGraph = false;
  if (m_ProductionUseRenderGraph && m_ProductionRenderTargetFbo != 0 &&
      m_ProductionRenderGraphDevice && m_ProductionRenderGraphQueue) {
    // ── RenderGraph path ──
    if (!m_ProductionRenderGraph) {
      m_ProductionRenderGraph = std::make_unique<Rendering::RenderGraph>();
    }
    m_ProductionRenderGraph->SetSurfaceIdentity(
        m_ProductionSurfaceGeneration, m_ProductionRenderTargetFbo);
    m_ProductionRenderGraph->Reset();

    if (!m_ProductionTransientHeap) {
      m_ProductionTransientHeap = std::make_unique<Rendering::TransientHeap>();
      m_ProductionTransientHeap->Initialize(*m_ProductionRenderGraphDevice);
    }

    // v1.34: RenderGraph can target a quad pane when the caller supplies the
    // pane rectangle (native bottom-left coords). Zero size keeps full-frame.
    const uint32_t vpWidth = viewportWidth > 0 ? viewportWidth : targetWidth;
    const uint32_t vpHeight = viewportHeight > 0 ? viewportHeight : targetHeight;
    StringID sPresentation = StringID::Runtime("production.Presentation");
    m_ProductionRenderGraph->AddPass("DrawMesh",
        [&](Rendering::RenderPassBuilder& b) {
          b.ImportTexture(sPresentation, nullptr, m_ProductionRenderTargetFbo);
          b.WriteTexture(sPresentation);
          if (msaaFbo != 0 && m_ActiveRenderWidth > 0) {
            b.SetViewport(0.0f, 0.0f, static_cast<float>(m_ActiveRenderWidth),
                          static_cast<float>(m_ActiveRenderHeight));
          } else {
            b.SetViewport(static_cast<float>(viewportX),
                static_cast<float>(viewportY),
                static_cast<float>(vpWidth), static_cast<float>(vpHeight));
          }
        },
        [&](Engine::RHI::IRHICommandList&) {
          // RenderGraph binds the presentation FBO before this pass.
          // MeshRenderer issues raw GL draw calls into the bound FBO.
          if (m_GL) {
            m_GL->Enable(GL_DEPTH_TEST);
            m_GL->DepthFunc(GL_LESS);
            m_GL->DepthMask(GL_TRUE);
            if (msaaFbo != 0)
              BeginProductionMsaaTarget();
          }
          m_Production3DMeshRenderer->SetCameraMatrices(viewMat, meshProjMat,
              activeCamera->GetPosition());
          // UI-EC EC-05: the debug view mode is scoped to the visible mesh
          // pass; the Object-ID pick pass below must stay solid.
          context.SetViewMode(m_ProductionViewMode);
          m_Production3DMeshRenderer->Render(meshObjects);
          context.SetViewMode(ViewMode::Normal);
          // Restore the pristine projection for the rest of the frame.
          m_Production3DMeshRenderer->SetCameraMatrices(viewMat, projMat,
              activeCamera->GetPosition());
        });

    // Shadow depth pass (ABI v1.53): rendered on the CPU before the graph
    // executes (or the direct path below), into the mapper's private FBO.
    // The currently bound FBO/viewport are restored so neither path notices.
    if (m_ProductionShadowEnabled && ProductionShadowValid() && m_GL) {
      m_ProductionShadowMapper->UpdateForFrame(
          viewMat, projMat, activeCamera->GetPosition(),
          activeCamera->GetNearPlane(), activeCamera->GetFarPlane());
      GLint savedFbo = 0;
      GLint savedViewport[4] = {};
      m_GL->GetIntegerv(GL_FRAMEBUFFER_BINDING, &savedFbo);
      m_GL->GetIntegerv(GL_VIEWPORT, savedViewport);
      const uint32_t shadowSize = m_ProductionShadowMapper->GetMapSize();
      m_GL->BindFramebuffer(GL_FRAMEBUFFER,
                            m_ProductionShadowMapper->GetFbo());
      m_GL->Viewport(0, 0, static_cast<GLsizei>(shadowSize),
                     static_cast<GLsizei>(shadowSize));
      m_GL->ClearDepth(1.0);
      m_GL->Enable(GL_DEPTH_TEST);
      m_GL->DepthFunc(GL_LESS);
      m_GL->Clear(GL_DEPTH_BUFFER_BIT);
      m_Production3DMeshRenderer->RenderShadowPass(meshObjects);
      m_GL->BindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(savedFbo));
      m_GL->Viewport(savedViewport[0], savedViewport[1], savedViewport[2],
                     savedViewport[3]);
    }

    if (m_ProductionRenderGraph->Compile(*m_ProductionTransientHeap)) {
      bool executed = m_ProductionRenderGraph->Execute(
          *m_ProductionRenderGraphDevice, *m_ProductionRenderGraphQueue);
      if (!executed) {
        Log::Error("[P4-E B1] RenderGraph Execute failed");
        m_Production3DRenderableCount = 0;
        return false;
      }
      usedRenderGraph = true;
      if (msaaFbo != 0)
        ResolveProductionMsaa(targetWidth, targetHeight);
      // Execute restored default FBO (binding 0). Rebind presentation FBO
      // so DebugDraw can draw into it; EngineHost will Unbind afterwards.
      if (m_GL) {
        m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionRenderTargetFbo);
        // The RenderGraph pass enables the scissor to confine its viewport. The
        // viewport alone already clips debug overlays, so clear the flag to keep
        // later clears/passes from being silently restricted.
        m_GL->Disable(GL_SCISSOR_TEST);
      }
    } else {
      Log::Error("[P4-E B1] RenderGraph compile failed, using Direct Renderer");
    }
  }

  if (!usedRenderGraph) {
    // Direct Renderer path (unchanged behavior)
    if (m_GL) {
      m_GL->Enable(GL_DEPTH_TEST);
      m_GL->DepthFunc(GL_LESS);
      m_GL->DepthMask(GL_TRUE);
      if (msaaFbo != 0)
        BeginProductionMsaaTarget();
    }
    m_Production3DMeshRenderer->SetCameraMatrices(viewMat, meshProjMat,
        activeCamera->GetPosition());
    context.SetViewMode(m_ProductionViewMode);
    m_Production3DMeshRenderer->Render(meshObjects);
    context.SetViewMode(ViewMode::Normal);
    m_Production3DMeshRenderer->SetCameraMatrices(viewMat, projMat,
        activeCamera->GetPosition());
    if (msaaFbo != 0)
      ResolveProductionMsaa(targetWidth, targetHeight);
  }

  m_LastProductionUsedRenderGraph = usedRenderGraph;

  // Screen-space Cavity/AO runs against the depth buffer the mesh pass just
  // wrote, before the DebugDraw overlays and pick pass, so selection outlines
  // and the gizmo are never dimmed by the AO term. E2.2 reuses the same pass as
  // an optional multiply composite on the Shaded channel.
  const bool ssaoOnShaded = m_ProductionViewMode == ViewMode::Normal &&
                            m_ProductionSSAOEnabled;
  if (m_ProductionViewMode == ViewMode::Cavity ||
      m_ProductionViewMode == ViewMode::GBuffer_AO || ssaoOnShaded) {
    const int32_t vpX = viewportWidth > 0 ? viewportX : 0;
    const int32_t vpY = viewportHeight > 0 ? viewportY : 0;
    const uint32_t vpW = viewportWidth > 0 ? viewportWidth : targetWidth;
    const uint32_t vpH = viewportHeight > 0 ? viewportHeight : targetHeight;
    const glm::mat4 projection = glm::make_mat4(projMat.Data());
    const glm::mat4 inverseProjection = glm::inverse(projection);
    const bool replaceColor = m_ProductionViewMode == ViewMode::GBuffer_AO;
    const float strength = ssaoOnShaded ? m_ProductionSSAOStrength : 1.0f;
    m_LastProductionAOPostRan = RenderProductionCavityPost(
        targetWidth, targetHeight, glm::value_ptr(inverseProjection), vpX, vpY,
        vpW, vpH, replaceColor, strength);
  }

  const bool aaChannel = m_ProductionViewMode == ViewMode::Normal ||
                         m_ProductionViewMode == ViewMode::Rendered;

  // Bloom (opt-in, 9.298) runs before AA so the resolve smooths it too.
  if (m_ProductionBloomEnabled && m_PostFxEnabled && viewportWidth <= 0 &&
      aaChannel) {
    RenderProductionBloomPost(targetWidth, targetHeight);
  }

  // AA: full-frame only, Shaded/Rendered channels only; runs after AO
  // compositing and before editor overlays so gizmo edges stay crisp.
  // TAA (opt-in, 9.282) replaces FXAA for the frame when it resolves.
  bool taaRan = false;
  if (m_ProductionTaaEnabled && m_PostFxEnabled && viewportWidth <= 0 &&
      aaChannel) {
    // Reprojection reuses the current depth buffer: reprojected history
    // uv = prevVP * world(vUv, depth), falling back to vUv when the
    // previous position is off-screen (the shader does that check).
    // The depth buffer was produced with meshProjMat (jitter included),
    // so reconstruct with exactly that projection (9.297).
    Mat4 viewProjMat;
    Mat4Multiply(meshProjMat, viewMat, viewProjMat);
    const glm::mat4 vp = glm::make_mat4(viewProjMat.Data());
    const glm::mat4 invVp = glm::inverse(vp);
    Mat4 invVpMat;
    Mat4Copy(glm::value_ptr(invVp), invVpMat);

    Mat4 prevVpMat;
    bool prevVpValid = prevMatricesValid;
    if (prevVpValid) {
      Mat4Multiply(prevProjMat, prevViewMat, prevVpMat);
      for (int i = 0; i < 16; ++i) {
        if (!std::isfinite(prevVpMat.data[i])) {
          prevVpValid = false;
          break;
        }
      }
    }

    // Velocity pass (9.310): only meaningful once history exists (the
    // first frame has nothing to reproject) and with a valid unjittered
    // previous pair. A scene switch resets the entity history.
    uint32_t velocityTexture = 0;
    if (m_ProductionVelocityReady && prevUnjitteredValid &&
        m_ProductionTaaHistoryValid && m_Production3DMeshRenderer) {
      if (m_LastVelocityScene != static_cast<const void*>(&scene)) {
        m_Production3DMeshRenderer->ResetVelocityHistory();
        m_LastVelocityScene = static_cast<const void*>(&scene);
      }
      if (RenderProductionVelocityPass(
              targetWidth, targetHeight, meshObjects, projMat, viewMat,
              prevUnjitteredProjMat, prevUnjitteredViewMat)) {
        velocityTexture = m_ProductionVelocityTex;
      }
    }

    taaRan = RenderProductionTaaPost(
        targetWidth, targetHeight, invVpMat,
        prevVpValid ? &prevVpMat : nullptr,
        m_ProductionRenderTargetDepthTexture, velocityTexture);
  }
  if (!taaRan && m_ProductionFxaaEnabled && m_PostFxEnabled &&
      viewportWidth <= 0 && aaChannel) {
    RenderProductionFxaaPost(targetWidth, targetHeight);
  }
  advanceProductionParticles(/*useSceneDepth=*/true);
  renderProductionParticles();

  // Hi-Z: build next frame's occlusion pyramid from this frame's
  // presentation depth. Must run before the pick pass below (which
  // clears depth). Skipped entirely when suppressed (override/pane).
  if (m_ProductionHiZEnabled && !m_ProductionHiZSuppressed && m_GL &&
      m_ProductionRenderTargetDepthTexture != 0 && targetWidth > 0 &&
      targetHeight > 0) {
    if (!m_ProductionHiZ)
      m_ProductionHiZ =
        std::make_unique<Rendering::HiZPyramid>(*m_GL, GetRenderContext());
    const glm::mat4 proj = glm::make_mat4(projMat.Data());
    const glm::mat4 invProj = glm::inverse(proj);
    if (!m_ProductionHiZ->BuildFromDepthTexture(
            m_ProductionRenderTargetDepthTexture, targetWidth, targetHeight,
            glm::value_ptr(invProj))) {
      Log::Warn("[HiZ] pyramid build failed; occlusion queries "
                "disabled until a build succeeds");
    }
  }
  m_ProductionHiZSuppressed = false;

  // C5-1: DebugDraw EndFrame after scene geometry
  if (drawEditorOverlays && m_ProductionDebugDrawReady && m_ProductionDebugDraw) {
    m_ProductionDebugDraw->EndFrame();
  }

  // VP3: production 3D Object-ID narrowphase. The 2D pick pass already wrote
  // sprite IDs; this pass draws mesh IDs over them where 3D geometry is closer.
  m_ProductionMeshPickEntityCount = 0;
  if (drawEditorOverlays && m_Production3DPickEnabled && m_ProductionPickPassEnabled &&
      m_ProductionMeshPickReady &&
      m_ProductionMeshPickShader && m_GL && !meshObjects.empty()) {
    const GLenum pickDrawBuffers[2] = {GL_NONE, GL_COLOR_ATTACHMENT1};
    const GLenum colorDrawBuffers[2] = {GL_COLOR_ATTACHMENT0, GL_NONE};
    m_GL->DrawBuffers(2, pickDrawBuffers);
    m_GL->Disable(GL_BLEND);
    m_GL->Disable(GL_SCISSOR_TEST);
    m_GL->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    m_GL->Clear(GL_DEPTH_BUFFER_BIT);
    m_GL->Enable(GL_DEPTH_TEST);
    m_GL->DepthFunc(GL_LESS);
    m_GL->DepthMask(GL_TRUE);
    m_Production3DMeshRenderer->SetCameraMatrices(
        viewMat, projMat, activeCamera->GetPosition());
    m_ProductionMeshPickEntityCount =
        m_Production3DMeshRenderer->RenderObjectIds(
            meshObjects, m_ProductionMeshPickShader);
    m_ProductionSelectionMaskDirty = true;
    m_GL->DrawBuffers(2, colorDrawBuffers);
  }

  m_Production3DRenderableCount = static_cast<uint32_t>(meshObjects.size());
  return true;
}

void Application::SetSelectionHighlightObjectIds(
    const std::vector<uint32_t>& objectIds) {
  // Keep the managed order (primary first) for the gizmo pivot/basis, but
  // drop zero tokens, which are never valid pick IDs.
  m_SelectionHighlightObjectIds.clear();
  m_SelectionHighlightObjectIds.reserve(objectIds.size());
  for (uint32_t id : objectIds) {
    if (id != 0) m_SelectionHighlightObjectIds.push_back(id);
  }
  m_SelectionHighlightCount =
      static_cast<uint32_t>(m_SelectionHighlightObjectIds.size());
  // The fragment shader binary-searches membership, so the upload copy must be
  // ascending. Duplicates are harmless for the search. Only a membership change
  // invalidates the R8 mask; the host republishes the same sorted set every
  // frame and an order-only change leaves the mask contents identical.
  std::vector<uint32_t> sorted = m_SelectionHighlightObjectIds;
  std::sort(sorted.begin(), sorted.end());
  if (sorted != m_SelectionHighlightSortedIds)
    m_ProductionSelectionMaskDirty = true;
  m_SelectionHighlightSortedIds = std::move(sorted);
  if (m_SelectionHighlightCount == 0)
    m_ScreenGizmoAnchorValid = false;
}

void Application::RenderProductionViewportBackground(uint32_t width,
                                                     uint32_t height,
                                                     EditorCamera *cameraOverride) {
  EditorCamera *activeCamera =
      cameraOverride ? cameraOverride : m_Production3DCamera.get();
  if (!m_GL || !m_ViewportGridShaderReady || !m_ViewportGridShader ||
      m_ViewportGridVao == 0 || !activeCamera || width == 0 ||
      height == 0) {
    static bool loggedUnavailable = false;
    if (!loggedUnavailable) {
      loggedUnavailable = true;
      Log::Warn("[P8-G9] backdrop unavailable: shader/camera/vao not ready");
    }
    return;
  }

  auto *shader = m_ViewportGridShader.get();
  const glm::mat4 viewProjection = glm::make_mat4(
      activeCamera->GetViewProjectionMatrixPtr());
  const glm::mat4 inverseViewProjection = glm::inverse(viewProjection);
  const Engine::Vec3 position = activeCamera->GetPosition();

  const GLenum colorBuffer[1] = {GL_COLOR_ATTACHMENT0};
  m_GL->DrawBuffers(1, colorBuffer);

  const bool blendWasEnabled = m_GL->IsEnabled(GL_BLEND) != 0;
  const bool depthWasEnabled = m_GL->IsEnabled(GL_DEPTH_TEST) != 0;
  GLboolean depthMask = GL_TRUE;
  m_GL->GetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
  m_GL->Disable(GL_DEPTH_TEST);
  m_GL->Disable(GL_BLEND);
  m_GL->DepthMask(GL_FALSE);

  shader->Bind();
  shader->SetMat4("u_InvViewProjection", glm::value_ptr(inverseViewProjection));
  const float cameraPosition[3] = {position.x, position.y, position.z};
  shader->SetVec3("u_CameraPos", cameraPosition);
  const float resolution[2] = {static_cast<float>(width),
                               static_cast<float>(height)};
  shader->SetVec2("u_Resolution", resolution);
  shader->SetFloat("u_CellSize", m_ProductionGridBaseCellSize);
  shader->SetFloat("u_Opacity", m_ProductionGridOpacity);
  shader->SetInt("u_Visible", m_ProductionGridVisible ? 1 : 0);

  m_GL->BindVertexArray(m_ViewportGridVao);
  if (TryBeginProductionDrawCall()) {
    m_GL->DrawArrays(GL_TRIANGLES, 0, 3);
  }
  m_GL->BindVertexArray(0);
  shader->Unbind();

  m_GL->DepthMask(depthMask);
  if (depthWasEnabled) m_GL->Enable(GL_DEPTH_TEST);
  if (blendWasEnabled) m_GL->Enable(GL_BLEND);
}

void Application::RenderProductionObjectIdHighlight(uint32_t pickTextureId,
                                                    uint32_t targetFbo,
                                                    uint32_t width,
                                                    uint32_t height) {
  if ((m_ProductionOverlayMask & 32u) != 0)
    return;
  if (!m_GL || !m_ProductionHoverHighlightShader || m_HoverHighlightVao == 0 ||
      (m_HoverHighlightEntityId == 0 && m_SelectionHighlightCount == 0) ||
      pickTextureId == 0 || targetFbo == 0 || width == 0 || height == 0)
    return;

  auto* shader = m_ProductionHoverHighlightShader.get();
  m_LastSelectionMaskUsed = false;

  // Upload the sorted selection set into an SSBO. The mask pass and the
  // fallback outline path binary-search it, which removes the old 64-id
  // uniform-array cap; hover stays a single token in a plain uniform.
  const size_t requiredBytes =
      std::max<size_t>(m_SelectionHighlightSortedIds.size(), 1) *
      sizeof(uint32_t);
  if (m_SelectionHighlightSsbo == 0)
    m_GL->GenBuffers(1, &m_SelectionHighlightSsbo);
  if (m_SelectionHighlightSsbo != 0) {
    m_GL->BindBuffer(GL_SHADER_STORAGE_BUFFER, m_SelectionHighlightSsbo);
    if (m_SelectionHighlightSsboBytes < requiredBytes) {
      m_GL->BufferData(GL_SHADER_STORAGE_BUFFER,
                       static_cast<GLsizeiptr>(requiredBytes),
                       m_SelectionHighlightSortedIds.data(),
                       GL_DYNAMIC_DRAW);
      m_SelectionHighlightSsboBytes = requiredBytes;
    } else if (!m_SelectionHighlightSortedIds.empty()) {
      m_GL->BufferSubData(
          GL_SHADER_STORAGE_BUFFER, 0,
          static_cast<GLsizeiptr>(requiredBytes),
          m_SelectionHighlightSortedIds.data());
    }
    m_GL->BindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, m_SelectionHighlightSsbo);
  }

  // Resolve membership once into an R8 mask. The pick pass already produced
  // the ids for this frame, so this is a fullscreen lookup, not a second
  // geometry pass. The outline shader then reads the mask for its five
  // neighbourhood tests instead of binary-searching per pixel.
  const bool useMask =
      m_ProductionSelectionMaskShader != nullptr &&
      m_SelectionHighlightCount > 0 && m_HoverHighlightVao != 0;
  if (useMask) {
    if (m_ProductionSelectionMaskFbo == 0 ||
        m_ProductionSelectionMaskWidth != width ||
        m_ProductionSelectionMaskHeight != height) {
      if (m_ProductionSelectionMaskFbo != 0) {
        m_GL->DeleteFramebuffers(1, &m_ProductionSelectionMaskFbo);
        m_ProductionSelectionMaskFbo = 0;
      }
      if (m_ProductionSelectionMaskTex != 0) {
        m_GL->DeleteTextures(1, &m_ProductionSelectionMaskTex);
        m_ProductionSelectionMaskTex = 0;
      }
      m_GL->GenTextures(1, &m_ProductionSelectionMaskTex);
      m_GL->BindTexture(GL_TEXTURE_2D, m_ProductionSelectionMaskTex);
      m_GL->TexImage2D(GL_TEXTURE_2D, 0, GL_R8,
                       static_cast<GLint>(width),
                       static_cast<GLint>(height), 0, GL_RED,
                       GL_UNSIGNED_BYTE, nullptr);
      m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
      m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
      m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      m_GL->GenFramebuffers(1, &m_ProductionSelectionMaskFbo);
      m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionSelectionMaskFbo);
      m_GL->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                 GL_TEXTURE_2D, m_ProductionSelectionMaskTex,
                                 0);
      if (m_GL->CheckFramebufferStatus(GL_FRAMEBUFFER) !=
          GL_FRAMEBUFFER_COMPLETE) {
        Log::Warn("[VP3-D] selection mask framebuffer incomplete; "
                  "outline keeps the fragment-side id search");
        m_GL->BindFramebuffer(GL_FRAMEBUFFER, 0);
        m_GL->DeleteFramebuffers(1, &m_ProductionSelectionMaskFbo);
        m_GL->DeleteTextures(1, &m_ProductionSelectionMaskTex);
        m_ProductionSelectionMaskFbo = 0;
        m_ProductionSelectionMaskTex = 0;
        m_ProductionSelectionMaskShader.reset();
      } else {
        m_ProductionSelectionMaskWidth = width;
        m_ProductionSelectionMaskHeight = height;
        m_ProductionSelectionMaskPickTexture = 0;
        m_ProductionSelectionMaskDirty = true;
      }
      m_GL->BindTexture(GL_TEXTURE_2D, 0);
    }
  }
  const bool maskReady = useMask && m_ProductionSelectionMaskFbo != 0;
  const bool maskNeedsBuild =
      maskReady &&
      (m_ProductionSelectionMaskDirty ||
       m_ProductionSelectionMaskPickTexture != pickTextureId);
  if (maskNeedsBuild) {
    const bool blendWasEnabled = m_GL->IsEnabled(GL_BLEND) != 0;
    const bool depthWasEnabled = m_GL->IsEnabled(GL_DEPTH_TEST) != 0;
    const bool scissorWasEnabled = m_GL->IsEnabled(GL_SCISSOR_TEST) != 0;

    m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionSelectionMaskFbo);
    const GLenum maskDrawBuffers[1] = {GL_COLOR_ATTACHMENT0};
    m_GL->DrawBuffers(1, maskDrawBuffers);
    m_GL->Viewport(0, 0, static_cast<GLint>(width),
                   static_cast<GLint>(height));
    m_GL->Disable(GL_BLEND);
    m_GL->Disable(GL_DEPTH_TEST);
    m_GL->Disable(GL_SCISSOR_TEST);

    auto* maskShader = m_ProductionSelectionMaskShader.get();
    maskShader->Bind();
    const GLuint maskProgram =
        static_cast<GLuint>(maskShader->GetNativeHandle());
    m_GL->ActiveTexture(GL_TEXTURE0);
    m_GL->BindTexture(GL_TEXTURE_2D, static_cast<GLuint>(pickTextureId));
    GLint maskLocation = m_GL->GetUniformLocation(maskProgram, "u_PickIds");
    if (maskLocation >= 0) m_GL->Uniform1i(maskLocation, 0);
    maskLocation = m_GL->GetUniformLocation(maskProgram, "u_SelectedCount");
    if (maskLocation >= 0)
      m_GL->Uniform1i(maskLocation,
                      static_cast<GLint>(m_SelectionHighlightCount));
    maskLocation = m_GL->GetUniformLocation(maskProgram, "u_TextureSize");
    if (maskLocation >= 0)
      m_GL->Uniform2i(maskLocation, static_cast<GLint>(width),
                      static_cast<GLint>(height));
    m_GL->BindVertexArray(static_cast<GLuint>(m_HoverHighlightVao));
    if (TryBeginProductionDrawCall()) {
      m_GL->DrawArrays(GL_TRIANGLES, 0, 3);
    }
    m_GL->BindVertexArray(0);
    m_GL->BindTexture(GL_TEXTURE_2D, 0);
    maskShader->Unbind();

    m_GL->BindFramebuffer(GL_FRAMEBUFFER, targetFbo);
    m_GL->Viewport(0, 0, static_cast<GLint>(width),
                   static_cast<GLint>(height));
    if (blendWasEnabled) m_GL->Enable(GL_BLEND);
    if (depthWasEnabled) m_GL->Enable(GL_DEPTH_TEST);
    if (scissorWasEnabled) m_GL->Enable(GL_SCISSOR_TEST);
    m_ProductionSelectionMaskPickTexture = pickTextureId;
    m_ProductionSelectionMaskDirty = false;
    ++m_SelectionMaskBuildCount;
  }
  if (maskReady) {
    m_LastSelectionMaskUsed = true;
  }

  // The mask pass switches framebuffers; restore the presentation target for
  // both the masked and fallback outline paths.
  m_GL->BindFramebuffer(GL_FRAMEBUFFER, targetFbo);
  m_GL->Viewport(0, 0, static_cast<GLint>(width),
                 static_cast<GLint>(height));

  shader->Bind();
  const GLuint program = static_cast<GLuint>(shader->GetNativeHandle());

  // Sampling attachment 1 is undefined while it is also a draw buffer.
  const GLenum colorDrawBuffers[2] = {GL_COLOR_ATTACHMENT0, GL_NONE};
  m_GL->DrawBuffers(2, colorDrawBuffers);

  const bool blendWasEnabled = m_GL->IsEnabled(GL_BLEND) != 0;
  const bool depthWasEnabled = m_GL->IsEnabled(GL_DEPTH_TEST) != 0;
  m_GL->Enable(GL_BLEND);
  m_GL->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  m_GL->Disable(GL_DEPTH_TEST);

  m_GL->ActiveTexture(GL_TEXTURE0);
  m_GL->BindTexture(GL_TEXTURE_2D, static_cast<GLuint>(pickTextureId));
  if (maskReady) {
    m_GL->ActiveTexture(GL_TEXTURE1);
    m_GL->BindTexture(GL_TEXTURE_2D, m_ProductionSelectionMaskTex);
    m_GL->ActiveTexture(GL_TEXTURE0);
  }
  GLint location = m_GL->GetUniformLocation(program, "u_PickIds");
  if (location >= 0) m_GL->Uniform1i(location, 0);
  location = m_GL->GetUniformLocation(program, "u_SelectionMask");
  if (location >= 0) m_GL->Uniform1i(location, 1);
  location = m_GL->GetUniformLocation(program, "u_UseSelectionMask");
  if (location >= 0)
    m_GL->Uniform1i(location, maskReady ? 1 : 0);
  location = m_GL->GetUniformLocation(program, "u_HoverId");
  if (location >= 0)
    m_GL->Uniform1i(location, static_cast<GLint>(m_HoverHighlightEntityId));
  location = m_GL->GetUniformLocation(program, "u_TextureSize");
  if (location >= 0)
    m_GL->Uniform2i(location, static_cast<GLint>(width), static_cast<GLint>(height));
  location = m_GL->GetUniformLocation(program, "u_HoverFill");
  if (location >= 0) m_GL->Uniform4f(location, 0.35f, 0.62f, 1.0f, 0.22f);
  location = m_GL->GetUniformLocation(program, "u_HoverOutline");
  if (location >= 0) m_GL->Uniform4f(location, 0.45f, 0.75f, 1.0f, 0.95f);
  location = m_GL->GetUniformLocation(program, "u_SelectedCount");
  if (location >= 0)
    m_GL->Uniform1i(location, static_cast<GLint>(m_SelectionHighlightCount));
  location = m_GL->GetUniformLocation(program, "u_SelectedFill");
  if (location >= 0) m_GL->Uniform4f(location, 1.0f, 0.72f, 0.18f, 0.24f);
  location = m_GL->GetUniformLocation(program, "u_SelectedOutline");
  if (location >= 0) m_GL->Uniform4f(location, 1.0f, 0.62f, 0.10f, 1.0f);

  m_GL->BindVertexArray(static_cast<GLuint>(m_HoverHighlightVao));
  if (TryBeginProductionDrawCall()) {
    m_GL->DrawArrays(GL_TRIANGLES, 0, 3);
  }
  m_GL->BindVertexArray(0);
  m_GL->BindTexture(GL_TEXTURE_2D, 0);
  if (maskReady) {
    m_GL->ActiveTexture(GL_TEXTURE1);
    m_GL->BindTexture(GL_TEXTURE_2D, 0);
    m_GL->ActiveTexture(GL_TEXTURE0);
  }
  m_GL->BindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, 0);
  m_GL->BindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
  shader->Unbind();

  if (!blendWasEnabled) m_GL->Disable(GL_BLEND);
  if (depthWasEnabled) m_GL->Enable(GL_DEPTH_TEST);
}

bool Application::RenderProductionFxaaPost(uint32_t targetWidth,
                                           uint32_t targetHeight) {
  if (!m_GL || !m_ProductionFxaaReady || !m_ProductionFxaaShader ||
      m_ProductionAOVao == 0 || m_ProductionRenderTargetFbo == 0 ||
      targetWidth == 0 || targetHeight == 0) {
    return false;
  }

  // Source = presentation FBO color attachment (bound by the caller).
  GLint sourceTex = 0;
  m_GL->GetFramebufferAttachmentParameteriv(
      GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
      GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &sourceTex);
  if (sourceTex <= 0) return false;

  // Lazy (re)allocate the FXAA target at the presentation size.
  if (m_ProductionFxaaFbo == 0 || m_ProductionFxaaWidth != targetWidth ||
      m_ProductionFxaaHeight != targetHeight) {
    if (m_ProductionFxaaFbo != 0) {
      m_GL->DeleteFramebuffers(1, &m_ProductionFxaaFbo);
      m_ProductionFxaaFbo = 0;
    }
    if (m_ProductionFxaaTex != 0) {
      m_GL->DeleteTextures(1, &m_ProductionFxaaTex);
      m_ProductionFxaaTex = 0;
    }
    m_GL->GenTextures(1, &m_ProductionFxaaTex);
    m_GL->BindTexture(GL_TEXTURE_2D, m_ProductionFxaaTex);
    m_GL->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8,
                     static_cast<GLint>(targetWidth),
                     static_cast<GLint>(targetHeight), 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, nullptr);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    m_GL->GenFramebuffers(1, &m_ProductionFxaaFbo);
    m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionFxaaFbo);
    m_GL->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D, m_ProductionFxaaTex, 0);
    const GLenum fxaaDrawBuffer[1] = {GL_COLOR_ATTACHMENT0};
    m_GL->DrawBuffers(1, fxaaDrawBuffer);
    if (m_GL->CheckFramebufferStatus(GL_FRAMEBUFFER) !=
        GL_FRAMEBUFFER_COMPLETE) {
      Log::Warn("[FXAA] framebuffer incomplete; FXAA disabled");
      m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionRenderTargetFbo);
      m_GL->DeleteFramebuffers(1, &m_ProductionFxaaFbo);
      m_ProductionFxaaFbo = 0;
      m_GL->DeleteTextures(1, &m_ProductionFxaaTex);
      m_ProductionFxaaTex = 0;
      m_ProductionFxaaWidth = 0;
      m_ProductionFxaaHeight = 0;
      m_ProductionFxaaReady = false;
      return false;
    }
    m_ProductionFxaaWidth = targetWidth;
    m_ProductionFxaaHeight = targetHeight;
  }

  const bool blendWasEnabled = m_GL->IsEnabled(GL_BLEND) != 0;
  const bool depthWasEnabled = m_GL->IsEnabled(GL_DEPTH_TEST) != 0;
  const bool scissorWasEnabled = m_GL->IsEnabled(GL_SCISSOR_TEST) != 0;
  GLint depthMask = GL_TRUE;
  m_GL->GetIntegerv(GL_DEPTH_WRITEMASK, &depthMask);

  m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionFxaaFbo);
  m_GL->Viewport(0, 0, static_cast<GLint>(targetWidth),
                 static_cast<GLint>(targetHeight));
  m_GL->Disable(GL_SCISSOR_TEST);
  m_GL->Disable(GL_BLEND);
  m_GL->Disable(GL_DEPTH_TEST);
  m_GL->DepthMask(GL_FALSE);
  m_GL->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

  auto *fxaa = m_ProductionFxaaShader.get();
  fxaa->Bind();
  m_GL->ActiveTexture(GL_TEXTURE0);
  m_GL->BindTexture(GL_TEXTURE_2D, static_cast<GLuint>(sourceTex));
  fxaa->SetInt("u_Source", 0);
  const float texelSize[2] = {1.0f / static_cast<float>(targetWidth),
                              1.0f / static_cast<float>(targetHeight)};
  fxaa->SetVec2("u_TexelSize", texelSize);
  m_GL->BindVertexArray(m_ProductionAOVao);
  if (TryBeginProductionDrawCall()) {
    m_GL->DrawArrays(GL_TRIANGLES, 0, 3);
  }
  m_GL->BindVertexArray(0);
  fxaa->Unbind();
  m_GL->BindTexture(GL_TEXTURE_2D, 0);

  // Resolve back into the presentation target (color only; the depth
  // texture the AO post samples was already consumed above).
  m_GL->BindFramebuffer(GL_READ_FRAMEBUFFER, m_ProductionFxaaFbo);
  m_GL->BindFramebuffer(GL_DRAW_FRAMEBUFFER, m_ProductionRenderTargetFbo);
  m_GL->BlitFramebuffer(0, 0, static_cast<GLint>(targetWidth),
                        static_cast<GLint>(targetHeight), 0, 0,
                        static_cast<GLint>(targetWidth),
                        static_cast<GLint>(targetHeight),
                        GL_COLOR_BUFFER_BIT, GL_NEAREST);
  m_GL->BindFramebuffer(GL_READ_FRAMEBUFFER, m_ProductionRenderTargetFbo);
  m_GL->BindFramebuffer(GL_DRAW_FRAMEBUFFER, m_ProductionRenderTargetFbo);

  m_GL->DepthMask(depthMask != 0 ? GL_TRUE : GL_FALSE);
  if (depthWasEnabled) m_GL->Enable(GL_DEPTH_TEST);
  else m_GL->Disable(GL_DEPTH_TEST);
  m_GL->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  if (blendWasEnabled) m_GL->Enable(GL_BLEND);
  else m_GL->Disable(GL_BLEND);
  if (scissorWasEnabled) m_GL->Enable(GL_SCISSOR_TEST);
  else m_GL->Disable(GL_SCISSOR_TEST);
  return true;
}

AAType Application::ProductionAAType() const {
  if (m_ProductionTaaEnabled) return AAType::TAA;
  if (m_ProductionFxaaEnabled) return AAType::FXAA;
  return AAType::None;
}

void Application::SetProductionAAType(AAType type) {
  switch (type) {
    case AAType::None:
      m_ProductionTaaEnabled = false;
      m_ProductionFxaaEnabled = false;
      break;
    case AAType::FXAA:
      m_ProductionTaaEnabled = false;
      m_ProductionFxaaEnabled = true;
      break;
    case AAType::TAA:
      m_ProductionTaaEnabled = true;
      m_ProductionFxaaEnabled = false;
      break;
    default:
      // SMAA has no implementation and MSAA is configured separately
      // (r_aa sample count): neither is a selectable production mode.
      return;
  }
  // A mode change restarts temporal history (it belongs to the mode) and
  // clears per-entity velocity history so the next resolve starts at zero.
  m_ProductionTaaHistoryValid = false;
  m_PrevUnjitteredValid = false;
  if (m_Production3DMeshRenderer) {
    m_Production3DMeshRenderer->ResetVelocityHistory();
    m_LastVelocityScene = nullptr;
  }
}

bool Application::RenderProductionVelocityPass(
    uint32_t targetWidth, uint32_t targetHeight,
    const std::vector<GameObject*>& objects,
    const Mat4& currProj, const Mat4& currView,
    const Mat4& prevProj, const Mat4& prevView) {
  if (!m_GL || !m_ProductionVelocityReady || !m_ProductionVelocityShader ||
      !m_Production3DMeshRenderer || targetWidth == 0 || targetHeight == 0) {
    return false;
  }

  if (m_ProductionVelocityTex == 0 || m_ProductionVelocityWidth != targetWidth ||
      m_ProductionVelocityHeight != targetHeight) {
    if (m_ProductionVelocityFbo != 0) {
      m_GL->DeleteFramebuffers(1, &m_ProductionVelocityFbo);
      m_ProductionVelocityFbo = 0;
    }
    if (m_ProductionVelocityTex != 0) {
      m_GL->DeleteTextures(1, &m_ProductionVelocityTex);
      m_ProductionVelocityTex = 0;
    }
    m_GL->GenTextures(1, &m_ProductionVelocityTex);
    m_GL->BindTexture(GL_TEXTURE_2D, m_ProductionVelocityTex);
    // RG16F: signed screen-space velocity, no filtering needed.
    m_GL->TexImage2D(GL_TEXTURE_2D, 0, GL_RG16F, static_cast<GLint>(targetWidth),
                     static_cast<GLint>(targetHeight), 0, GL_RG, GL_FLOAT,
                     nullptr);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    m_GL->GenFramebuffers(1, &m_ProductionVelocityFbo);
    m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionVelocityFbo);
    m_GL->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D, m_ProductionVelocityTex, 0);
    const GLenum drawBuffer[1] = {GL_COLOR_ATTACHMENT0};
    m_GL->DrawBuffers(1, drawBuffer);
    if (m_GL->CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
      Log::Warn("[TAA] velocity framebuffer incomplete; per-object velocity disabled");
      m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionRenderTargetFbo);
      m_GL->DeleteFramebuffers(1, &m_ProductionVelocityFbo);
      m_ProductionVelocityFbo = 0;
      m_GL->DeleteTextures(1, &m_ProductionVelocityTex);
      m_ProductionVelocityTex = 0;
      m_ProductionVelocityWidth = 0;
      m_ProductionVelocityHeight = 0;
      return false;
    }
    m_ProductionVelocityWidth = targetWidth;
    m_ProductionVelocityHeight = targetHeight;
  }

  Mat4 currViewProj;
  Mat4 prevViewProj;
  Mat4Multiply(currProj, currView, currViewProj);
  Mat4Multiply(prevProj, prevView, prevViewProj);

  const bool depthWasEnabled = m_GL->IsEnabled(GL_DEPTH_TEST) != 0;
  const bool blendWasEnabled = m_GL->IsEnabled(GL_BLEND) != 0;
  m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionVelocityFbo);
  m_GL->Viewport(0, 0, static_cast<GLint>(targetWidth),
                 static_cast<GLint>(targetHeight));
  m_GL->Disable(GL_SCISSOR_TEST);
  m_GL->Disable(GL_DEPTH_TEST);
  m_GL->Disable(GL_BLEND);
  // Sentinel: nothing drawn here -> pure camera reprojection in the resolve.
  const float sentinel = -1000.0f;
  m_GL->ClearColor(sentinel, sentinel, 0.0f, 1.0f);
  m_GL->Clear(GL_COLOR_BUFFER_BIT);

  const uint32_t draws = m_Production3DMeshRenderer->RenderVelocity(
      objects, m_ProductionVelocityShader, currViewProj, prevViewProj);

  if (depthWasEnabled) m_GL->Enable(GL_DEPTH_TEST);
  else m_GL->Disable(GL_DEPTH_TEST);
  if (blendWasEnabled) m_GL->Enable(GL_BLEND);
  else m_GL->Disable(GL_BLEND);
  m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionRenderTargetFbo);
  return draws > 0;
}

bool Application::RenderProductionTaaPost(uint32_t targetWidth,
                                          uint32_t targetHeight,
                                          const Mat4& inverseViewProj,
                                          const Mat4* prevViewProj,
                                          uint32_t depthTexture,
                                          uint32_t velocityTexture) {
  if (!m_GL || !m_ProductionTaaReady || !m_ProductionTaaShader ||
      m_ProductionAOVao == 0 || m_ProductionRenderTargetFbo == 0 ||
      targetWidth == 0 || targetHeight == 0) {
    return false;
  }

  // Source = presentation FBO color attachment (bound by the caller).
  GLint sourceTex = 0;
  m_GL->GetFramebufferAttachmentParameteriv(
      GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
      GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &sourceTex);
  if (sourceTex <= 0) return false;

  // Lazy (re)allocate the history ping-pong at presentation size. A
  // resize resets history validity (first resolve then uses weight 0).
  if (m_ProductionTaaFbo[0] == 0 || m_ProductionTaaWidth != targetWidth ||
      m_ProductionTaaHeight != targetHeight) {
    for (int i = 0; i < 2; ++i) {
      if (m_ProductionTaaFbo[i] != 0) {
        m_GL->DeleteFramebuffers(1, &m_ProductionTaaFbo[i]);
        m_ProductionTaaFbo[i] = 0;
      }
      if (m_ProductionTaaTex[i] != 0) {
        m_GL->DeleteTextures(1, &m_ProductionTaaTex[i]);
        m_ProductionTaaTex[i] = 0;
      }
      m_GL->GenTextures(1, &m_ProductionTaaTex[i]);
      m_GL->BindTexture(GL_TEXTURE_2D, m_ProductionTaaTex[i]);
      m_GL->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8,
                       static_cast<GLint>(targetWidth),
                       static_cast<GLint>(targetHeight), 0, GL_RGBA,
                       GL_UNSIGNED_BYTE, nullptr);
      m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      m_GL->GenFramebuffers(1, &m_ProductionTaaFbo[i]);
      m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionTaaFbo[i]);
      m_GL->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                 GL_TEXTURE_2D, m_ProductionTaaTex[i], 0);
      const GLenum taaDrawBuffer[1] = {GL_COLOR_ATTACHMENT0};
      m_GL->DrawBuffers(1, taaDrawBuffer);
      if (m_GL->CheckFramebufferStatus(GL_FRAMEBUFFER) !=
          GL_FRAMEBUFFER_COMPLETE) {
        Log::Warn("[TAA] framebuffer incomplete; TAA disabled");
        m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionRenderTargetFbo);
        for (int k = 0; k < 2; ++k) {
          if (m_ProductionTaaFbo[k] != 0) {
            m_GL->DeleteFramebuffers(1, &m_ProductionTaaFbo[k]);
            m_ProductionTaaFbo[k] = 0;
          }
          if (m_ProductionTaaTex[k] != 0) {
            m_GL->DeleteTextures(1, &m_ProductionTaaTex[k]);
            m_ProductionTaaTex[k] = 0;
          }
        }
        m_ProductionTaaWidth = 0;
        m_ProductionTaaHeight = 0;
        m_ProductionTaaReady = false;
        return false;
      }
    }
    m_ProductionTaaWidth = targetWidth;
    m_ProductionTaaHeight = targetHeight;
    m_ProductionTaaHistoryIndex = 0;
    m_ProductionTaaHistoryValid = false;
    // Wave 2: resize invalidates the per-entity velocity history together
    // with the unjittered previous pair so the next frame starts clean.
    m_PrevUnjitteredValid = false;
    if (m_Production3DMeshRenderer) {
      m_Production3DMeshRenderer->ResetVelocityHistory();
      m_LastVelocityScene = nullptr;
    }
  }

  const uint32_t readIndex = m_ProductionTaaHistoryIndex;
  const uint32_t writeIndex = 1 - readIndex;

  const bool blendWasEnabled = m_GL->IsEnabled(GL_BLEND) != 0;
  const bool depthWasEnabled = m_GL->IsEnabled(GL_DEPTH_TEST) != 0;
  const bool scissorWasEnabled = m_GL->IsEnabled(GL_SCISSOR_TEST) != 0;
  GLint depthMask = GL_TRUE;
  m_GL->GetIntegerv(GL_DEPTH_WRITEMASK, &depthMask);

  m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionTaaFbo[writeIndex]);
  m_GL->Viewport(0, 0, static_cast<GLint>(targetWidth),
                 static_cast<GLint>(targetHeight));
  m_GL->Disable(GL_SCISSOR_TEST);
  m_GL->Disable(GL_BLEND);
  m_GL->Disable(GL_DEPTH_TEST);
  m_GL->DepthMask(GL_FALSE);
  m_GL->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

  auto *taa = m_ProductionTaaShader.get();
  taa->Bind();
  m_GL->ActiveTexture(GL_TEXTURE0);
  m_GL->BindTexture(GL_TEXTURE_2D, static_cast<GLuint>(sourceTex));
  taa->SetInt("u_Current", 0);
  m_GL->ActiveTexture(GL_TEXTURE1);
  m_GL->BindTexture(GL_TEXTURE_2D, m_ProductionTaaTex[readIndex]);
  taa->SetInt("u_History", 1);
  const float texelSize[2] = {1.0f / static_cast<float>(targetWidth),
                             1.0f / static_cast<float>(targetHeight)};
  taa->SetVec2("u_TexelSize", texelSize);
  // 0 on the first frame after (re)allocation: history is undefined.
  taa->SetFloat("u_BlendFactor", m_ProductionTaaHistoryValid ? 0.9f : 0.0f);
  // Depth-based history reprojection (9.296) needs both the previous
  // view-projection and this frame's depth texture.
  const bool reproject = prevViewProj != nullptr && depthTexture != 0;
  taa->SetInt("u_UseReprojection", reproject ? 1 : 0);
  taa->SetMat4("u_InvViewProj", inverseViewProj.Data());
  if (prevViewProj) taa->SetMat4("u_PrevViewProj", prevViewProj->Data());
  if (reproject) {
    m_GL->ActiveTexture(GL_TEXTURE2);
    m_GL->BindTexture(GL_TEXTURE_2D, depthTexture);
    taa->SetInt("u_Depth", 2);
  }
  // Per-object velocity (9.310): the resolve dilates it to the closest
  // depth and falls back to camera reprojection on sentinel pixels.
  if (velocityTexture != 0) {
    m_GL->ActiveTexture(GL_TEXTURE3);
    m_GL->BindTexture(GL_TEXTURE_2D, velocityTexture);
    taa->SetInt("u_Velocity", 3);
    taa->SetInt("u_UseVelocity", 1);
  } else {
    taa->SetInt("u_UseVelocity", 0);
  }
  m_GL->BindVertexArray(m_ProductionAOVao);
  if (TryBeginProductionDrawCall()) {
    m_GL->DrawArrays(GL_TRIANGLES, 0, 3);
  }
  m_GL->BindVertexArray(0);
  taa->Unbind();
  m_GL->ActiveTexture(GL_TEXTURE3);
  m_GL->BindTexture(GL_TEXTURE_2D, 0);
  m_GL->ActiveTexture(GL_TEXTURE2);
  m_GL->BindTexture(GL_TEXTURE_2D, 0);
  m_GL->ActiveTexture(GL_TEXTURE1);
  m_GL->BindTexture(GL_TEXTURE_2D, 0);
  m_GL->ActiveTexture(GL_TEXTURE0);
  m_GL->BindTexture(GL_TEXTURE_2D, 0);

  // Resolve back into the presentation target so FXAA/overlays keep
  // reading the same attachment as before.
  m_GL->BindFramebuffer(GL_READ_FRAMEBUFFER, m_ProductionTaaFbo[writeIndex]);
  m_GL->BindFramebuffer(GL_DRAW_FRAMEBUFFER, m_ProductionRenderTargetFbo);
  m_GL->BlitFramebuffer(0, 0, static_cast<GLint>(targetWidth),
                        static_cast<GLint>(targetHeight), 0, 0,
                        static_cast<GLint>(targetWidth),
                        static_cast<GLint>(targetHeight),
                        GL_COLOR_BUFFER_BIT, GL_NEAREST);
  m_GL->BindFramebuffer(GL_READ_FRAMEBUFFER, m_ProductionRenderTargetFbo);
  m_GL->BindFramebuffer(GL_DRAW_FRAMEBUFFER, m_ProductionRenderTargetFbo);

  m_GL->DepthMask(depthMask != 0 ? GL_TRUE : GL_FALSE);
  if (depthWasEnabled) m_GL->Enable(GL_DEPTH_TEST);
  else m_GL->Disable(GL_DEPTH_TEST);
  m_GL->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  if (blendWasEnabled) m_GL->Enable(GL_BLEND);
  else m_GL->Disable(GL_BLEND);
  if (scissorWasEnabled) m_GL->Enable(GL_SCISSOR_TEST);
  else m_GL->Disable(GL_SCISSOR_TEST);

  // The just-written texture becomes next frame's history.
  m_ProductionTaaHistoryIndex = writeIndex;
  m_ProductionTaaHistoryValid = true;
  return true;
}

void Application::SetProductionBloomThreshold(float threshold) {
  if (!std::isfinite(threshold)) return;
  m_ProductionBloomThreshold = std::clamp(threshold, 0.0f, 1.0f);
}

void Application::SetProductionBloomIntensity(float intensity) {
  if (!std::isfinite(intensity)) return;
  m_ProductionBloomIntensity = std::clamp(intensity, 0.0f, 5.0f);
}

bool Application::RenderProductionBloomPost(uint32_t targetWidth,
                                            uint32_t targetHeight) {
  if (!m_GL || !m_ProductionBloomReady || m_ProductionAOVao == 0 ||
      m_ProductionRenderTargetFbo == 0 || targetWidth == 0 ||
      targetHeight == 0) {
    return false;
  }

  // Source = presentation FBO color attachment (bound by the caller).
  GLint sourceTex = 0;
  m_GL->GetFramebufferAttachmentParameteriv(
      GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
      GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME, &sourceTex);
  if (sourceTex <= 0) return false;

  const uint32_t halfW = (std::max)(1u, targetWidth / 2);
  const uint32_t halfH = (std::max)(1u, targetHeight / 2);

  // Lazy (re)allocate the half-res ping-pong targets + shared FBO.
  if (m_ProductionBloomTex[0] == 0 || m_ProductionBloomWidth != halfW ||
      m_ProductionBloomHeight != halfH) {
    if (m_ProductionBloomFbo == 0) m_GL->GenFramebuffers(1, &m_ProductionBloomFbo);
    for (int i = 0; i < 2; ++i) {
      if (m_ProductionBloomTex[i] != 0) {
        m_GL->DeleteTextures(1, &m_ProductionBloomTex[i]);
        m_ProductionBloomTex[i] = 0;
      }
      m_GL->GenTextures(1, &m_ProductionBloomTex[i]);
      m_GL->BindTexture(GL_TEXTURE_2D, m_ProductionBloomTex[i]);
      m_GL->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, static_cast<GLint>(halfW),
                      static_cast<GLint>(halfH), 0, GL_RGBA,
                      GL_UNSIGNED_BYTE, nullptr);
      m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
      m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    m_GL->BindTexture(GL_TEXTURE_2D, 0);
    m_ProductionBloomWidth = halfW;
    m_ProductionBloomHeight = halfH;
  }

  // std140 params UBO at binding point 0 (the shaders declare it).
  if (m_ProductionBloomParamsUbo == 0) {
    m_GL->GenBuffers(1, &m_ProductionBloomParamsUbo);
    m_GL->BindBuffer(GL_UNIFORM_BUFFER, m_ProductionBloomParamsUbo);
    m_GL->BufferData(GL_UNIFORM_BUFFER,
                     static_cast<GLsizeiptr>(sizeof(Rendering::PostProcessUBO)),
                     nullptr, GL_STREAM_DRAW);
    m_GL->BindBuffer(GL_UNIFORM_BUFFER, 0);
  }
  Rendering::PostProcessUBO params;
  params.bloomThreshold = m_ProductionBloomThreshold;
  params.bloomIntensity = m_ProductionBloomIntensity;
  params.bloomRadius = 0.05f;
  m_GL->BindBuffer(GL_UNIFORM_BUFFER, m_ProductionBloomParamsUbo);
  m_GL->BufferSubData(GL_UNIFORM_BUFFER, 0,
                      static_cast<GLsizeiptr>(sizeof(params)), &params);
  m_GL->BindBufferBase(GL_UNIFORM_BUFFER, 0, m_ProductionBloomParamsUbo);
  m_GL->BindBuffer(GL_UNIFORM_BUFFER, 0);

  const bool blendWasEnabled = m_GL->IsEnabled(GL_BLEND) != 0;
  const bool depthWasEnabled = m_GL->IsEnabled(GL_DEPTH_TEST) != 0;
  const bool scissorWasEnabled = m_GL->IsEnabled(GL_SCISSOR_TEST) != 0;
  GLint depthMask = GL_TRUE;
  m_GL->GetIntegerv(GL_DEPTH_WRITEMASK, &depthMask);

  m_GL->Disable(GL_BLEND);
  m_GL->Disable(GL_DEPTH_TEST);
  m_GL->Disable(GL_SCISSOR_TEST);
  m_GL->DepthMask(GL_FALSE);
  m_GL->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

  const auto drawStage = [&](int shaderIndex, uint32_t destination) {
    m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionBloomFbo);
    m_GL->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D, destination, 0);
    const GLenum drawBuffer[1] = {GL_COLOR_ATTACHMENT0};
    m_GL->DrawBuffers(1, drawBuffer);
    m_GL->Viewport(0, 0, static_cast<GLint>(halfW), static_cast<GLint>(halfH));
    m_ProductionBloomShaders[shaderIndex]->Bind();
    m_GL->BindVertexArray(m_ProductionAOVao);
    if (TryBeginProductionDrawCall()) {
      m_GL->DrawArrays(GL_TRIANGLES, 0, 3);
    }
    m_GL->BindVertexArray(0);
    m_ProductionBloomShaders[shaderIndex]->Unbind();
    // Detach so the next stage can attach a different texture.
    m_GL->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D, 0, 0);
  };
  const float halfTexel[2] = {1.0f / static_cast<float>(halfW),
                             1.0f / static_cast<float>(halfH)};

  // 1. Bright extract: presentation -> A.
  m_GL->ActiveTexture(GL_TEXTURE0);
  m_GL->BindTexture(GL_TEXTURE_2D, static_cast<GLuint>(sourceTex));
  m_ProductionBloomShaders[0]->SetInt("u_SceneColor", 0);
  drawStage(0, m_ProductionBloomTex[0]);

  // 2. Kawase downsample: A -> B.
  m_GL->BindTexture(GL_TEXTURE_2D, m_ProductionBloomTex[0]);
  m_ProductionBloomShaders[1]->SetInt("u_Source", 0);
  m_ProductionBloomShaders[1]->SetVec2("u_TexelSize", halfTexel);
  drawStage(1, m_ProductionBloomTex[1]);

  // 3. Kawase upsample + add: low B + high A -> A.
  m_GL->BindTexture(GL_TEXTURE_2D, m_ProductionBloomTex[1]);
  m_GL->ActiveTexture(GL_TEXTURE1);
  m_GL->BindTexture(GL_TEXTURE_2D, m_ProductionBloomTex[0]);
  m_GL->ActiveTexture(GL_TEXTURE0);
  m_ProductionBloomShaders[2]->SetInt("u_LowRes", 0);
  m_ProductionBloomShaders[2]->SetInt("u_HighRes", 1);
  m_ProductionBloomShaders[2]->SetFloat("u_Intensity", 1.0f);
  drawStage(2, m_ProductionBloomTex[0]);

  // 4. Composite: scene + bloom(A) -> B (same-texture feedback avoided).
  m_GL->BindTexture(GL_TEXTURE_2D, static_cast<GLuint>(sourceTex));
  m_GL->ActiveTexture(GL_TEXTURE1);
  m_GL->BindTexture(GL_TEXTURE_2D, m_ProductionBloomTex[0]);
  m_GL->ActiveTexture(GL_TEXTURE0);
  m_ProductionBloomShaders[3]->SetInt("u_SceneColor", 0);
  m_ProductionBloomShaders[3]->SetInt("u_Bloom", 1);
  drawStage(3, m_ProductionBloomTex[1]);

  // 5. Upscale the composited result back into the presentation target.
  m_GL->BindFramebuffer(GL_READ_FRAMEBUFFER, m_ProductionBloomFbo);
  m_GL->FramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                             GL_TEXTURE_2D, m_ProductionBloomTex[1], 0);
  m_GL->BindFramebuffer(GL_DRAW_FRAMEBUFFER, m_ProductionRenderTargetFbo);
  m_GL->BlitFramebuffer(0, 0, static_cast<GLint>(halfW),
                        static_cast<GLint>(halfH), 0, 0,
                        static_cast<GLint>(targetWidth),
                        static_cast<GLint>(targetHeight),
                        GL_COLOR_BUFFER_BIT, GL_LINEAR);
  m_GL->BindFramebuffer(GL_READ_FRAMEBUFFER, m_ProductionRenderTargetFbo);
  m_GL->BindFramebuffer(GL_DRAW_FRAMEBUFFER, m_ProductionRenderTargetFbo);

  m_GL->ActiveTexture(GL_TEXTURE1);
  m_GL->BindTexture(GL_TEXTURE_2D, 0);
  m_GL->ActiveTexture(GL_TEXTURE0);
  m_GL->BindTexture(GL_TEXTURE_2D, 0);

  m_GL->DepthMask(depthMask != 0 ? GL_TRUE : GL_FALSE);
  if (depthWasEnabled) m_GL->Enable(GL_DEPTH_TEST);
  else m_GL->Disable(GL_DEPTH_TEST);
  if (blendWasEnabled) m_GL->Enable(GL_BLEND);
  else m_GL->Disable(GL_BLEND);
  if (scissorWasEnabled) m_GL->Enable(GL_SCISSOR_TEST);
  else m_GL->Disable(GL_SCISSOR_TEST);
  return true;
}

bool Application::RenderProductionCavityPost(
    uint32_t targetWidth, uint32_t targetHeight,
    const float inverseProjection[16],
    int32_t viewportX, int32_t viewportY,
    uint32_t viewportWidth, uint32_t viewportHeight,
    bool replaceColor, float strength) {
  if (!m_GL || !m_ProductionAOPostReady || !m_ProductionCavityShader ||
      !m_ProductionAOCompositeShader || m_ProductionAOVao == 0 ||
      m_ProductionRenderTargetDepthTexture == 0 ||
      m_ProductionRenderTargetFbo == 0 || targetWidth == 0 ||
      targetHeight == 0 || viewportWidth == 0 || viewportHeight == 0) {
    return false;
  }

  // Lazy (re)allocate the AO target at the presentation size. GL_R8 keeps the
  // term single-channel; the composite shader broadcasts it to RGB.
  if (m_ProductionAOFbo == 0 || m_ProductionAOWidth != targetWidth ||
      m_ProductionAOHeight != targetHeight) {
    if (m_ProductionAOFbo != 0) {
      m_GL->DeleteFramebuffers(1, &m_ProductionAOFbo);
      m_ProductionAOFbo = 0;
    }
    if (m_ProductionAOTex != 0) {
      m_GL->DeleteTextures(1, &m_ProductionAOTex);
      m_ProductionAOTex = 0;
    }
    m_GL->GenTextures(1, &m_ProductionAOTex);
    m_GL->BindTexture(GL_TEXTURE_2D, m_ProductionAOTex);
    m_GL->TexImage2D(GL_TEXTURE_2D, 0, GL_R8,
                     static_cast<GLint>(targetWidth),
                     static_cast<GLint>(targetHeight), 0, GL_RED,
                     GL_UNSIGNED_BYTE, nullptr);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    m_GL->TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    m_GL->GenFramebuffers(1, &m_ProductionAOFbo);
    m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionAOFbo);
    m_GL->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D, m_ProductionAOTex, 0);
    const GLenum aoDrawBuffer[1] = {GL_COLOR_ATTACHMENT0};
    m_GL->DrawBuffers(1, aoDrawBuffer);
    if (m_GL->CheckFramebufferStatus(GL_FRAMEBUFFER) !=
        GL_FRAMEBUFFER_COMPLETE) {
      Log::Warn("[VP-AO] AO framebuffer incomplete; post-process disabled");
      m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionRenderTargetFbo);
      m_GL->DeleteFramebuffers(1, &m_ProductionAOFbo);
      m_ProductionAOFbo = 0;
      m_GL->DeleteTextures(1, &m_ProductionAOTex);
      m_ProductionAOTex = 0;
      m_ProductionAOWidth = 0;
      m_ProductionAOHeight = 0;
      return false;
    }
    m_ProductionAOWidth = targetWidth;
    m_ProductionAOHeight = targetHeight;
  }

  const bool blendWasEnabled = m_GL->IsEnabled(GL_BLEND) != 0;
  const bool depthWasEnabled = m_GL->IsEnabled(GL_DEPTH_TEST) != 0;
  const bool scissorWasEnabled = m_GL->IsEnabled(GL_SCISSOR_TEST) != 0;
  GLboolean depthMask = GL_TRUE;
  m_GL->GetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);

  // Pass 1: estimate AO from the depth buffer into the R8 target. The
  // presentation depth texture is not attached to this FBO, so sampling it
  // while rendering here is legal (no feedback loop).
  m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionAOFbo);
  m_GL->Viewport(viewportX, viewportY, static_cast<GLint>(viewportWidth),
                 static_cast<GLint>(viewportHeight));
  m_GL->Enable(GL_SCISSOR_TEST);
  m_GL->Scissor(viewportX, viewportY, static_cast<GLint>(viewportWidth),
                static_cast<GLint>(viewportHeight));
  m_GL->Disable(GL_BLEND);
  m_GL->Disable(GL_DEPTH_TEST);
  m_GL->DepthMask(GL_FALSE);
  m_GL->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

  auto *cavity = m_ProductionCavityShader.get();
  cavity->Bind();
  m_GL->ActiveTexture(GL_TEXTURE0);
  m_GL->BindTexture(GL_TEXTURE_2D, m_ProductionRenderTargetDepthTexture);
  cavity->SetInt("u_DepthMap", 0);
  cavity->SetMat4("u_InvProjection", inverseProjection);
  const float texelSize[2] = {1.0f / static_cast<float>(targetWidth),
                              1.0f / static_cast<float>(targetHeight)};
  cavity->SetVec2("u_TexelSize", texelSize);
  // Radius/AO are tuned for depth-curvature occlusion: 6px radius keeps
  // creases dark without flooding broad surfaces, and MaxDelta rejects
  // silhouette jumps so object edges do not halo.
  cavity->SetFloat("u_Radius", 6.0f);
  cavity->SetFloat("u_Strength", strength < 0.0f ? 0.0f
                     : (strength > 1.0f ? 1.0f : strength));
  cavity->SetFloat("u_Bias", 0.35f);
  cavity->SetFloat("u_MaxDelta", 20.0f);

  m_GL->BindVertexArray(m_ProductionAOVao);
  if (TryBeginProductionDrawCall()) {
    m_GL->DrawArrays(GL_TRIANGLES, 0, 3);
  }
  m_GL->BindVertexArray(0);
  cavity->Unbind();

  // Pass 2: composite into the presentation target. Cavity multiplies the
  // already-rendered colour by the AO term; the AO debug channel replaces it
  // with the raw term.
  m_GL->BindFramebuffer(GL_FRAMEBUFFER, m_ProductionRenderTargetFbo);
  m_GL->Viewport(viewportX, viewportY, static_cast<GLint>(viewportWidth),
                 static_cast<GLint>(viewportHeight));
  m_GL->Scissor(viewportX, viewportY, static_cast<GLint>(viewportWidth),
                static_cast<GLint>(viewportHeight));
  m_GL->Enable(GL_SCISSOR_TEST);
  m_GL->Disable(GL_DEPTH_TEST);
  m_GL->DepthMask(GL_FALSE);
  m_GL->ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
  if (replaceColor) {
    m_GL->Disable(GL_BLEND);
  } else {
    m_GL->Enable(GL_BLEND);
    m_GL->BlendFunc(GL_ZERO, GL_SRC_COLOR);
  }

  auto *composite = m_ProductionAOCompositeShader.get();
  composite->Bind();
  m_GL->ActiveTexture(GL_TEXTURE0);
  m_GL->BindTexture(GL_TEXTURE_2D, m_ProductionAOTex);
  composite->SetInt("u_AOTex", 0);
  m_GL->BindVertexArray(m_ProductionAOVao);
  if (TryBeginProductionDrawCall()) {
    m_GL->DrawArrays(GL_TRIANGLES, 0, 3);
  }
  m_GL->BindVertexArray(0);
  composite->Unbind();
  m_GL->BindTexture(GL_TEXTURE_2D, 0);

  // Restore the state later passes (DebugDraw overlays, pick pass) rely on.
  m_GL->DepthMask(depthMask);
  if (depthWasEnabled) m_GL->Enable(GL_DEPTH_TEST);
  else m_GL->Disable(GL_DEPTH_TEST);
  m_GL->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  if (blendWasEnabled) m_GL->Enable(GL_BLEND);
  else m_GL->Disable(GL_BLEND);
  if (!scissorWasEnabled) m_GL->Disable(GL_SCISSOR_TEST);
  return true;
}

void Application::RenderProductionScreenGizmo(uint32_t width, uint32_t height,
                                              Scene &scene,
                                              EditorCamera *cameraOverride) {
  // A stale probe must never outlive the frame that produced it.
  m_ScreenGizmoProbe = ScreenGizmoProbe{};
  const bool cursorPivot = (m_ProductionGizmoFlags & 0x40) != 0;
  const EditorCamera *gizmoCamera =
      cameraOverride ? cameraOverride : m_Production3DCamera.get();
  if (!m_GL || !gizmoCamera || !m_ProductionDebugDrawReady ||
      !m_ProductionDebugDraw || width == 0 || height == 0) {
    return;
  }

  Engine::Vec3 pivotPositions[kMaxSelectionHighlightPivots]{};
  uint32_t pivotCount = 0;
  for (uint32_t index = 0; index < m_SelectionHighlightCount; ++index) {
    auto *object = scene.FindByID(m_SelectionHighlightObjectIds[index]);
    if (!object) continue;
    const auto &world = object->GetTransform().GetWorldMatrix();
    if (pivotCount < kMaxSelectionHighlightPivots) {
      pivotPositions[pivotCount++] = Engine::Vec3{
          world.data[12], world.data[13], world.data[14]};
    }
  }
  const bool builtInEnabled =
      ((m_ProductionGizmoFlags >> 1) & 0x3) != 0 &&
      (pivotCount > 0 || cursorPivot);
  const auto &customGizmo = m_ProductionCustomGizmo;
  const bool customEnabled =
      customGizmo.enabled && !customGizmo.segments.empty();
  if (!builtInEnabled && !customEnabled) return;
  if (!cursorPivot && pivotCount == 0 && !customGizmo.hasPivot) return;

  // Median uses the average of all selected objects. Active and Individual
  // draw the single gizmo at the primary selection, matching the managed hit
  // test and the per-object Individual transform semantics. Cursor uses the
  // explicit scene cursor and can be shown even with an empty selection.
  const Engine::Vec3 pivotPoint =
      (cursorPivot || pivotCount > 0)
          ? (cursorPivot
                 ? m_ProductionCursorPosition
                 : Engine::Editor::ScreenGizmoSelectionPivot(
                       pivotPositions, pivotCount,
                       (m_ProductionGizmoFlags & 0x20) != 0))
          : Engine::Vec3{};
  const glm::vec3 pivot(pivotPoint.x, pivotPoint.y, pivotPoint.z);

  // M2.2: the gizmo is authored in pixels but placed in world space on the
  // plane through the pivot (normal = camera forward). That keeps the handle
  // length/positions pixel-exact *and* lets the GPU depth buffer decide what is
  // hidden, instead of a managed 2D overlay that can never be occluded.
  Engine::Editor::ScreenGizmoCamera camera{};
  std::memcpy(camera.viewProjection.data,
              gizmoCamera->GetViewProjectionMatrixPtr(),
              sizeof(float32) * 16);
  camera.position = gizmoCamera->GetPosition();
  camera.forward = gizmoCamera->GetForwardVector();
  camera.tool = std::clamp((m_ProductionGizmoFlags >> 1) & 0x3, 0, 3);
  if (m_ProductionGizmoBasisValid) {
    // Gimbal orientation: the managed side sends the three Euler-ring axes in
    // the op-31 strArg `;g=` suffix, so the drawn basis is exactly the one the
    // hit test uses.
    camera.axisX = m_ProductionGizmoBasisX;
    camera.axisY = m_ProductionGizmoBasisY;
    camera.axisZ = m_ProductionGizmoBasisZ;
  } else if ((m_ProductionGizmoFlags & 0x1) != 0) {
    // Local gizmo basis comes from the first selected object. Selection order
    // is primary-first from the managed side, so this is the active element.
    for (uint32_t index = 0; index < m_SelectionHighlightCount; ++index) {
      auto *object = scene.FindByID(m_SelectionHighlightObjectIds[index]);
      if (!object) continue;
      const auto &world = object->GetTransform().GetWorldMatrix();
      const auto basis = [&](int column, Engine::Vec3 fallback) {
        Engine::Vec3 axis{world.data[column * 4 + 0],
                          world.data[column * 4 + 1],
                          world.data[column * 4 + 2]};
        const float length = Engine::Vec3::Length(axis);
        return length > 1e-5f ? axis * (1.0f / length) : fallback;
      };
      camera.axisX = basis(0, Engine::Vec3{1.0f, 0.0f, 0.0f});
      camera.axisY = basis(1, Engine::Vec3{0.0f, 1.0f, 0.0f});
      camera.axisZ = basis(2, Engine::Vec3{0.0f, 0.0f, 1.0f});
      break;
    }
  } else if ((m_ProductionGizmoFlags & 0x10) != 0) {
    // View orientation: X follows screen right, Y screen up, Z the camera
    // forward. The managed hit test derives the same basis from the same
    // view-projection matrix, so the drawn and draggable axes cannot drift.
    Engine::Editor::ScreenGizmoViewBasis(camera.forward, &camera.axisX,
                                         &camera.axisY, &camera.axisZ);
  }
  camera.viewportWidth = static_cast<float32>(width);
  camera.viewportHeight = static_cast<float32>(height);

  Engine::Vec2 hover{};
  const Engine::Vec2 *hoverPointer = nullptr;
  if (m_ScreenGizmoHoverValid) {
    hover = Engine::Vec2(m_ScreenGizmoHoverX, m_ScreenGizmoHoverY);
    hoverPointer = &hover;
  }

  Engine::Editor::ScreenGizmoFrame frame{};
  if (builtInEnabled) {
    if (!Engine::Editor::BuildScreenGizmoFrame(
            camera, Engine::Vec3(pivot.x, pivot.y, pivot.z), hoverPointer,
            &frame)) {
      if (!customEnabled) return;
      frame = Engine::Editor::ScreenGizmoFrame{};
    }
  }
  bool customAppended = false;
  if (customEnabled) {
    customAppended = Engine::Editor::AppendScreenGizmoCustomGeometry(
        camera, Engine::Vec3(pivot.x, pivot.y, pivot.z), customGizmo, &frame);
  }
  if (frame.visible.empty() && frame.occluded.empty()) return;

  Engine::Rendering::DebugDraw::View view{};
  view.viewProjection = camera.viewProjection;
  auto &draw = *m_ProductionDebugDraw;
  if (draw.BeginFrame(view, 0.016f) !=
      Engine::Rendering::DebugDraw::Status::Ok) {
    m_ScreenGizmoProbe.valid = false;
    return;
  }

  // Pass 1 (visible): depth-tested, fully opaque. Pass 2 (occluded): the same
  // geometry with depth testing off and a ~27% translucent color, so the part
  // hidden by scene geometry still reads as a ghost.
  const Engine::Editor::ScreenGizmoPassStats stats =
      Engine::Editor::SubmitScreenGizmoFrame(draw, frame);

  draw.EndFrame();

  // M2.2 test seam: report what was actually submitted, not what was intended.
  ScreenGizmoProbe &probe = m_ScreenGizmoProbe;
  probe.valid = true;
  probe.originX = frame.origin.x;
  probe.originY = frame.origin.y;
  for (int axis = 0; axis < 3; ++axis) {
    probe.tipX[axis] = frame.tips[axis].x;
    probe.tipY[axis] = frame.tips[axis].y;
    probe.axisVisible[axis] = frame.axisVisible[axis];
  }
  probe.visibleLines = stats.visibleLines;
  probe.occludedLines = stats.occludedLines;
  probe.occludedAlpha = stats.occludedAlpha;
  probe.visiblePassDepthTested = true;
  probe.occludedPassDepthTested = false;
  probe.hoveredAxis = frame.hoveredAxis;
  probe.centerHovered = frame.centerHovered;
  probe.customGizmoEnabled = customEnabled;
  probe.customSegments =
      customAppended ? static_cast<uint32_t>(customGizmo.segments.size()) : 0u;
  probe.customActiveId = customAppended ? customGizmo.activeId : -1;
}

void Application::Run() {

  // ── 内存泄露检测（Debug 模式，退出时自动报告） ──
#if defined(_DEBUG) && defined(_WIN32)
  _CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_LEAK_CHECK_DF);
#endif

  // ── 初始化日志系统 ──
  Log::Init();

  // ── 将栈分配器注入工厂，所有子系统对象从连续内存池分配 ──
  m_Factory.SetAllocator(&m_SubsystemAllocator);
  g_SubsystemAllocator = &m_SubsystemAllocator;

  // ── 初始化崩溃报告系统 ──
  CrashHandler::Init("crashes");

  if (!m_SubsystemManager.Initialize()) {
    Log::Error("Subsystem initialization failed, aborting.");
    return;
  }

  // ── 初始化高精度计时器 ──
  Time::Init();

  // ── 初始化 Profiler（Tracy GPU 上下文 + 日志输出） ──
  // 必须在 JobSystem::Init() 之前调用！
  // Profiler 的初始化（特别是 TRACY_DELAYED_INIT）需要在主线程上完成校准。
  // 如果工作线程先调用 Tracy 宏（如 PROFILE_SET_THREAD_NAME），
  // 校准代码会在工作线程上执行并触发 std::system_error 崩溃。
  Profiler::Init();
  PROFILE_FRAME_START;

  // ── 初始化 Job 系统（线程池） ──
  // 传入 hardware_concurrency 个线程，预留 1 核给未来渲染线程
	JobSystem::Init(0);

  // ── 初始化场景管理器（工业级异步加载/切换/预加载） ──
  SceneManager::Init();

  OnStartup();

  // ── 初始化视口 FBO（在窗口和上下文就绪后） ──
  InitViewportFBO();

  // 设置 resize 回调
  m_ViewportPanel.SetResizeCallback([this](int32 w, int32 h) {
    ResizeViewportFBO(w, h);
  });

  // 设置编辑器相机初始视口尺寸
  m_EditorCamera.SetViewportSize(
      static_cast<float32>(m_ViewportPanel.GetWidth()),
      static_cast<float32>(m_ViewportPanel.GetHeight()));

  // ── 启动文件监视器（在资源加载完成后） ──
  if (auto *fw = FileWatcher::Get())
    fw->Start();
  while (!m_Window->ShouldClose()) {
    const double frameStartSec = Time::GetTimeD();
    // ============================================================
    // 阶段 1：消息泵 + 窗口状态感知的帧率控制
    // ============================================================
    if (m_LoopMode == LoopMode::Adaptive) {
      // ── 自适应双模式 ──
      if (m_Window->IsActive() && !m_Window->IsMinimized()) {
        // 激活模式：非阻塞轮询，全速渲染
        m_Window->PollEvents();
      } else {
        // ── 后台模式：阻塞等待事件，零 CPU 占用 ──
        m_Window->WaitEvents(0.1);

        // 窗口最小化时完全跳过这一帧
        if (m_Window->IsMinimized()) {
          continue;
        }

        // ── 窗口正在被拖动调整大小 → 降帧到 ~30fps 保证窗口操作流畅 ──
        if (m_Window->IsResizing()) {
          std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
      }
    } else {
      // ── 传统模式（Variable / Fixed）：不感知窗口状态 ──
      m_Window->PollEvents();
    }

    // ============================================================
    // 阶段 2：Delta Time（引擎统一维护，高精度 double）
    // ============================================================
    Time::UpdateDeltaTime();
    float32 dt = Time::GetDeltaTime();

    // Console key bindings (bind command): rising-edge execution.
    ConsoleCommandRegistry::Instance().PollKeyBindings();

    // Settings hot-reload: stat the active settings file every 120 frames;
    // Preferences-window saves land on the same main file (9.188).
    if (m_FrameCount % 120 == 0) {
      PollEngineSettingsHotReload();
    }

    // ============================================================
    // 阶段 3：UI 帧开始（内含 NewFrame + 输入抢占）
    // ============================================================
    MemoryTracker::FrameStart();

    if (auto *ui = UIManager::Get())
      ui->Begin();

    // ── 阶段 3.3：更新场景管理器（异步加载流水线轮询、分帧激活、超时检测） ──
    SceneManager::Update(dt);

    // ============================================================
    // 阶段 3.5：ViewportPanel 已内部管理 EditorCamera 的输入和更新
    // 不再需要 Application 层的 m_EditorCamera（双相机冗余处理）
    // ============================================================
    // m_EditorCamera 保留仅用于旧模式 m_RenderDefaultQuad 的渲染矩阵
    // 让它的更新与 ViewportPanel 相机同步，避免额外开销
    if (m_RenderDefaultQuad) {
      m_EditorCamera.SetActive(m_ViewportPanel.IsHovered() ||
                               m_ViewportPanel.IsFocused());
      m_EditorCamera.ProcessInput(dt);
      m_EditorCamera.OnUpdate(dt);
    }

    // ============================================================
    // 阶段 4：更新（混合驱动 — 全局策略 + 子系统独立策略）
    // ============================================================
    if (m_LoopMode == LoopMode::Fixed) {
      // 固定步长模式 (Fixed 60Hz) 带漂移修正
      static const float32 fixedDt = 1.0f / 60.0f;
      static const int32   maxIter = 10;     // 防止螺旋过载
      static float64 acc = 0.0;

      // 每 600 帧（~10 秒）用绝对时间校准一次累加器，消除累积漂移
      static uint32 calibrateCounter = 0;
      if (++calibrateCounter >= 600) {
        acc = Time::CalibrateAccumulator(acc, fixedDt);
        calibrateCounter = 0;
      }

      // 累加器始终使用真实帧间隔；时间缩放由 InternalUpdate 内对每个固定
      // 步长的乘法体现，否则 Fixed 模式会把 TimeScale 应用两次。
      acc = IsSimulationPaused() ? 0.0 : acc + static_cast<float64>(dt);

      // 暂停时必须每帧推进一次菜单/输入，即使固定步长累加器为 0；
      // 否则 Fixed 模式下 ESC 无法恢复，菜单动画也会停住。
      if (IsSimulationPaused()) {
        InternalUpdate(0.0f);
      }

      int32 iterations = 0;
      while (!IsSimulationPaused() && acc >= fixedDt && iterations < maxIter) {
        InternalUpdate(fixedDt);
        if (IsSimulationPaused()) {
          // 菜单在本帧打开了暂停：丢弃积压时间，避免恢复时补帧。
          acc = 0.0;
          break;
        }
        acc -= fixedDt;
        ++iterations;
      }
      // 超过迭代上限 → 重置累加器，丢弃溢出时间以避免螺旋过载
      if (iterations >= maxIter) {
        acc = 0.0;
      }
      // 渲染插值因子（用于骨骼/动画视觉平滑）
      m_RenderAlpha = static_cast<float>(acc / fixedDt);  // 0~1
    } else {
      // Variable / Adaptive 模式都使用真实 dt
      InternalUpdate(dt);
      m_RenderAlpha = 1.0f;  // 无插值
    }

    // ============================================================
    // 阶段 5：每帧检测文件变更，触发热加载
    // ============================================================
    if (auto *rm = ResourceManager::Get())
      rm->PollHotReload();

    // ============================================================
    // 阶段 6：构建 UI（仅在可见时执行）
    // ============================================================
    if (auto *ui = UIManager::Get(); ui && ui->IsVisible()) {
      // ── 确保 PerformanceWindow 持有渲染上下文指针 ──
      auto* ctx = m_Window->GetContext();
      m_PerfWindow.SetRenderContext(ctx);

      // Read the previous frame's counters without consuming them; the
      // destructive reset happens once before this frame's render below.
      const uint32 drawCalls = ctx->GetDrawCallCount();
      const uint32 vertexCount = ctx->GetVertexCount();
      const uint32 triCount = ctx->GetTriangleCount();

      // 基础统计（物理世界在 standalone 模式不存在，保持如实 0；
      // 音频与纹理缓存使用真实运行计数）
      const uint32 activeOneShots = static_cast<uint32>(
          std::max(0, Audio::GetActiveOneShotCount()));
      const uint32 cachedTextures = static_cast<uint32>(
          (std::min)(m_TextureManager.Count(),
                     static_cast<size_t>(std::numeric_limits<uint32>::max())));
      const float32 frameTimeMs =
          (std::isfinite(dt) && dt > 0.0f) ? dt * 1000.0f : 0.0f;
      m_PerfWindow.FeedStats(frameTimeMs, drawCalls, 0, 0, activeOneShots,
                             cachedTextures);

      // 几何体统计
      m_PerfWindow.SetGeometryCount(vertexCount, triCount);

      // GPU 耗时 (从时间戳查询)
      GPUProfileFrame gpuFrame;
      const bool gpuValid = ctx->GetGPUProfileFrame(gpuFrame);
      const float32 gpuTimeMs = gpuValid ? gpuFrame.GetTotalMs() : 0.0f;
      m_PerfWindow.SetGPUTime(gpuTimeMs);

      // 填充 GPU Profiler 快照；无有效数据时清空旧 pass，避免残留。
      GPUProfilerSnapshot snap;
      if (gpuValid) {
        snap.passCount = (std::min)(gpuFrame.passCount,
                                     static_cast<uint32>(GPUProfilerSnapshot::kMaxPasses));
        for (uint32 i = 0; i < snap.passCount; ++i) {
          snap.passes[i].name   = gpuFrame.passes[i].passName;
          snap.passes[i].timeMs = gpuFrame.passes[i].elapsedMs;
        }
      }
      m_PerfWindow.SetGPUProfiler(snap);

      // CPU 耗时 = 帧总时间 - 有效 GPU 耗时 (近似，clamp >= 0)
      m_PerfWindow.SetCPUTime(PerformanceWindow::ComputeCPUTimeMs(
          frameTimeMs, gpuTimeMs, gpuValid));

      // 显存占用
      m_PerfWindow.SetVRAMUsage(
        ctx->GetTextureVRAMBytes(),
        ctx->GetBufferVRAMBytes(),
        0 // model bytes — 暂未单独跟踪
      );

      // ── UI 容器布局 ──
      if (m_UseEngineEditorDockspace) {
        // ── EngineEditor 自管理布局 ──
        // 由 EngineEditor::OnImGui() 内部自行创建全屏 DockSpace 窗口
        //（含内嵌菜单栏），因此不在 Application 层包裹 DockspaceBuilder。
        //
        // 性能窗口仍由 Application 控制绘制，但其窗口会被 EngineEditor
        // 的 DockSpace 系统管理，用户可拖拽停靠。
        if (m_DrawPerformanceWindow)
          m_PerfWindow.OnImGui();
        if (m_MemoryPanel.IsVisible())
          m_MemoryPanel.OnImGui();

        // 子类自定义 UI（通常为 EngineEditor::OnImGui()）
        OnImGui();

        // ── 绘制内置游戏菜单（仅在游戏运行状态下渲染） ──
        if (m_IsPlaying && m_MenuManager.IsVisible())
          m_MenuManager.OnImGui();
      } else {
        // ── 传统 Dockspace 工作台 ──
        // 所有编辑器面板被包裹在 DockspaceBuilder 中，形成 Unity/Unreal
        // 风格的可拖拽面板系统
        DockspaceBuilder dockspace;
        dockspace.Begin("MainDockspace");

        // 绘制性能监控窗口（可由子类通过 m_DrawPerformanceWindow=false
        // 交给 Editor 管理）
        if (m_DrawPerformanceWindow)
          m_PerfWindow.OnImGui();
        if (m_MemoryPanel.IsVisible())
          m_MemoryPanel.OnImGui();

        // 子类自定义 UI
        OnImGui();

        // ── 绘制内置游戏菜单（仅在游戏运行状态下渲染） ──
        if (m_IsPlaying && m_MenuManager.IsVisible())
          m_MenuManager.OnImGui();

        dockspace.End();
      }

      DrawCrosshairOverlay();
    }

    // ============================================================
    // 阶段 7：渲染
    // ============================================================
    // Reset frame counters once before rendering, independent of UI
    // visibility so the draw-call budget always starts a fresh frame.
    if (auto* ctx = m_Window ? m_Window->GetContext() : nullptr) {
      (void)ctx->GetAndResetDrawCallCount();
      (void)ctx->GetAndResetVertexCount();
      (void)ctx->GetAndResetTriangleCount();
    }
    InternalRender();

    // ── UI 帧结束 ──
    if (auto *ui = UIManager::Get())
      ui->End();

    // ============================================================
    // 阶段 8：预捕获截屏（供崩溃报告使用）
    // ============================================================
    // Full-frame readback every frame costs a pipeline stall + a
    // full-frame copy; the crash screenshot tolerates being up to
    // ~0.5s stale, so capture every 30th rendered frame instead.
    // (m_FrameCount also drives GetFrameCount() here — it was never
    // incremented before.)
    if ((m_FrameCount++ % 30) == 0) {
      int32 sw = 0, sh = 0;
      std::vector<uint8_t> pixels;
      if (auto* ctx = m_Window->GetContext()) {
        if (ctx->CaptureFrameBuffer(sw, sh, pixels)) {
          Engine::ScreenshotCapture::CaptureFrame(sw, sh, pixels.data());
        }
      }
    }

    // ============================================================
    // 阶段 9：Swap Buffers + 帧尾消息泵
    // ============================================================
    m_Window->OnUpdate();

    // ── 阶段 9：Job 系统轮询（处理主线程回调） ──
    if (auto* js = JobSystem::Get())
      js->PollCompleted();

    // ── 帧标记（Tracy Profiler） ──
    PROFILE_FRAME("MainLoop");

    // ── 内存帧快照 ──
    MemoryTracker::FrameEnd();

    // ── 帧率上限：补足本帧预算（设置 targetFPS；0=不限；最小化
    // continue 路径自然绕过本帧 pacing）
    if (m_TargetFpsCap > 0) {
      const int64_t sleepMs = Time::FramePacingSleepMs(
          frameStartSec, Time::GetTimeD(), m_TargetFpsCap);
      if (sleepMs > 0)
        std::this_thread::sleep_for(std::chrono::milliseconds(sleepMs));
    }
  }

  // GP1-DX 启动调查（2026-08-26）：主循环退出点取证。若此前无
  // "WindowClose: OS-initiated" 告警，则 ShouldClose 由内部置位
  // （需排查 glfwSetWindowShouldClose 调用者）；有则来自 OS 关闭消息。
  {
    const double uptimeSec = Time::GetElapsedSinceInit();
    Log::Warn("Main loop exited after {:.1f}s (see preceding "
              "WindowClose warning for origin)", uptimeSec);
  }

  // ── 关闭场景管理器 ──
  SceneManager::Shutdown();

  // ── 先关闭 UI（必须在 SubsystemManager 析构前，因为后者会销毁窗口，
  //     而 ImGui 后端清理需要有效的 GLFW/OpenGL 上下文） ──
  UIManager::Shutdown();

  // ── Job 系统关闭 ──
  JobSystem::Shutdown();
}

} // namespace Engine

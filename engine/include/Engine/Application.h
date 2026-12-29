#pragma once

#include "Engine/Core/IGraphicsFactory.h"
#include "Engine/Core/IWindow.h"
#include "Engine/Core/Memory/StackAllocator.h"
#include "Engine/Core/RenderResources/Shader.h"
#include "Engine/Core/RenderResources/Texture.h"
#include "Engine/Core/RenderResources/TextureManager.h"
#include "Engine/Core/RenderResources/VertexArray.h"
#include "Engine/Core/Renderer/OrthographicCamera.h"
#include "Engine/Core/SubsystemManager.h"
#include "Engine/Core/SubsystemConfig.h"
#include "Engine/Core/EngineSettings.h"
#include "Engine/Core/JobSystem.h"
#include "Engine/Core/MenuManager.h"
#include "Engine/Core/NavMesh.h"
#include "Engine/Rendering/GLShadowMapper.h"
#include "Engine/Core/PauseController.h"
#include "Engine/Core/Scene/SceneManager.h"
#include "Engine/PerformanceWindow.h"
#include "Engine/MemoryPanel.h"
#include "Engine/Types.h"
#include "Engine/UIManager.h"
#include "Engine/Editor/EditorCamera.h"
#include "Engine/Editor/ScreenGizmoGeometry.h"
#include "Engine/Audio/AudioSystem.h"
#include "Engine/Rendering/DebugDraw/DebugDraw.h"
#include "Engine/Rendering/DebugDraw/Physics/PhysicsDebugDrawAdapter2D.h"
#include "Engine/Rendering/DebugDraw/Physics/PhysicsDebugDrawAdapter3D.h"
#include "Engine/Rendering/GraphRetirement.h"
#include <filesystem>
#include <functional>
#include "Engine/Editor/EditorCameraInput.h"
#include "Engine/Editor/ViewportPanel.h"
#include "Engine/OpenGL/OpenGLFramebuffer.h"
#include <cstddef>
#include <memory>
#include <vector>
#include <unordered_map>

// 前向声明
struct GladGLContext;
class OpenGLFramebuffer;


namespace Engine {

class IWindow;
class Shader;
class VertexArray;
class Texture;
class TextureManager;
class IGraphicsFactory;
class IAudioEngine;
class OrthographicCamera;
class SceneRenderer;
class MeshRenderer;
class GameObject;
class Mesh;
class GPUParticleSystem;
struct GPUParticleConfig;

namespace AssetImport {
struct MeshMaterialBinding;
}

namespace Rendering {
class RenderGraph;
class TransientHeap;
class IBLBaker;
class HiZPyramid;
}

namespace RHI {
class IRHIDevice;
class IRHICommandQueue;
class IRHITexture;
}
class Scene;
class ConsolePanel;

// Defined in Engine/Core/PostProcessingDebug.h; opaque declaration
// keeps this header light (fixed underlying type is required).
enum class AAType : uint8_t;

enum class LoopMode {
  Variable, // 可变步长：每帧 dt 取决于实际时间
  Fixed,    // 固定步长：物理/逻辑固定 60Hz，渲染按实际帧率
  Adaptive  // 自适应：激活时正常渲染，后台时降帧/阻塞等待
};

/**
 * @brief 引擎应用基类
 *
 * 使用 SubsystemManager 管理所有子系统的初始化/关闭顺序：
 *   1. 子类在构造函数中通过 RegisterSubsystem() 注册各子系统
 *   2. Run() 调用 SubsystemManager::Initialize() 按阶段顺序启动
 *   3. 析构时自动逆序关闭
 *
 * 示例：
 *   class MyApp : public Application {
 *       MyApp(IGraphicsFactory& factory) : Application(factory) {
 *           RegisterSubsystem("MySystem", SubsystemPhase::Custom, [this]{ ...
 * });
 *       }
 *   };
 */
class Application {
public:
  // ── 构造 / 析构 ──
  Application(IGraphicsFactory &factory, bool headless = false);
  virtual ~Application();

  // ── Settings file operations (console config command) ──
  // Save overwrites the file at path with the live settings object.
  // Load applies the file (missing file -> defaults created, per
  // EngineSettings::Load) and re-applies to live state immediately.
  bool SaveEngineSettingsFile(const std::string& path);
  void LoadEngineSettingsFile(const std::string& path);
  /// Reset to defaults, load and apply a settings file WITHOUT changing the
  /// active auto-persist path (project-scoped host settings; no implicit
  /// disk writes from runtime setters/console commands).
  void LoadEngineSettingsSnapshot(const std::string& path);
  void ResetEngineSettingsToDefaults();
  /// Poll the active settings file for external changes and reload/apply it.
  /// Returns true when a reload happened. The main loop calls this every
  /// 120 frames; headless/host loops may call it explicitly.
  bool PollEngineSettingsHotReload();

  // ── 全局实例（Phase 7 bridge 访问用） ──
  static Application* s_Instance;
  static Application* GetInstance() { return s_Instance; }
  static bool IsSubsystemAllocatorPresent();

  // ── 主循环 ──
  void Run();

  bool InitializeHeadless();
  bool PumpOneFrame(float32 dt);
  void Shutdown();
  bool IsInitialized() const { return m_Initialized; }
  bool IsHeadless() const { return m_Headless; }
  /// Ask the main window to close (console `exit`); false when there
  /// is no window to close (headless).
  bool RequestQuit();
  /// Test seam: attach a window to a headless Application so real-window
  /// display commands and settings reload can be exercised without GL init.
  void SetWindowForTesting(std::unique_ptr<IWindow> window);
  /// Test seam: set the auto-persist target used by live display commands
  /// (production uses the main engine_settings.json path from InitWindow).
  void SetActiveSettingsPathForTesting(const std::string& path);

  /// Monotonic application frame counter used by structured logging. It
  /// advances once per PumpOneFrame, independent of render success.
  uint64_t GetFrameCount() const { return m_FrameCount; }

  // ── HRC-3 P1：production-owned scene render（headless 也能真的画场景）──
  //
  // 语义：把 session 场景里的**真实 renderable**（SpriteComponent）经由 production
  // SceneRenderer / ISpriteBatch 画进**当前已绑定**的 framebuffer。
  //
  // 约束（见 docs/Editor-Avalonia-HRC3-P1P2-Contract.md）：
  // - P1-H1/H2：与 ViewportPanel / EngineEditor **完全无关**（不调用 ViewportPanel::OnUpdate，
  //   不依赖 legacy ViewportPanel 的 MRT FBO / ImGui / readback 缓冲）；
  // - P1-H3：渲染由既有 frame/pump 驱动，本类不引入任何 tick 源；
  // - P1-H5：只画真实场景内容 —— **没有 clear-only 成功**，场景无可渲染内容时返回 false；
  // - P1-H7：失败一律返回 false，由调用方转成 typed failure，不得静默降级为 clear-only。
  //
  // 首次调用时惰性创建 sprite-batch 渲染资源（复用 assets/shaders/sprite_batch.{vert,frag}，
  // 与 OpenGLSpriteBatch 的顶点布局一致）；创建失败返回 false。
  bool InitProductionRenderResources(IRenderContext &context);
  bool RenderProductionFrame(IRenderContext &context, Scene &scene,
                             uint32_t targetWidth, uint32_t targetHeight);
  /// 上一次 RenderProductionFrame 绘制的 renderable 数量（0 = 没有真实内容）。
  uint32_t LastProductionRenderableCount() const { return m_ProductionRenderableCount; }
  uint32_t LastProduction3DRenderableCount() const { return m_Production3DRenderableCount; }
  uint32_t LastProductionMeshPickCountForTesting() const {
    return m_ProductionMeshPickEntityCount;
  }

  // P4-B C2: production 3D scene render
  bool InitProduction3DRenderResources(IRenderContext &context);
   /// @param advanceParticles When true, steps the production GPU particle
   /// simulation once for this call. Multi-pane hosts pass true only for the
   /// first pane frame and false for secondary panes / the isolated Game View
   /// pass so a single host frame advances particles exactly once; every 2D
   /// call still renders the current particle state with its own camera and
   /// viewport rectangle.
   bool RenderProduction3DFrame(IRenderContext &context, Scene &scene,
                               uint32_t targetWidth, uint32_t targetHeight,
                               float32 deltaSeconds = 1.0f / 60.0f,
                               bool drawEditorOverlays = true,
                               EditorCamera *cameraOverride = nullptr,
                               bool advanceParticles = true,
                               int32_t viewportX = 0,
                               int32_t viewportY = 0,
                               uint32_t viewportWidth = 0,
                               uint32_t viewportHeight = 0);
   /// v1.34: the optional viewport rectangle above is in the presentation
   /// target's native (bottom-left) coordinates. A zero width/height keeps the
   /// historical full-frame viewport. The RenderGraph mesh pass uses it so quad
   /// panes no longer need to fall back to the Direct renderer.
   /// Draws the gradient + infinite XZ grid backdrop into the currently bound
   /// presentation target. Call after the FBO clear and before the 2D/3D passes.
   /// `cameraOverride` renders the backdrop from an alternate camera (quad view);
   /// null keeps the live production camera.
   void RenderProductionViewportBackground(uint32_t width, uint32_t height,
                                           EditorCamera *cameraOverride = nullptr);
   /// Draws the screen-space selection gizmo from the 2D sprite camera. Call
   /// after the highlight pass so the handles sit above the selected outline.
   /// v1.34: `cameraOverride` targets one quad pane; the caller sets the GL
   /// viewport/scissor to that pane and passes its size, so the gizmo projects
   /// with the pane camera instead of the live slot. Null keeps the live camera.
   void RenderProductionScreenGizmo(uint32_t width, uint32_t height,
                                     Scene &scene,
                                     EditorCamera *cameraOverride = nullptr);
  /// Anchor the screen-space selection gizmo at the last successful pick
  /// pixel. The 2D sprite anchor and the 3D camera are separate spaces.
  void SetScreenGizmoAnchor(float x, float y, bool valid) {
    m_ScreenGizmoAnchorX = x;
    m_ScreenGizmoAnchorY = y;
    m_ScreenGizmoAnchorValid = valid;
  }
  void SetScreenGizmoHover(float x, float y, bool valid) {
    m_ScreenGizmoHoverX = x;
    m_ScreenGizmoHoverY = y;
    m_ScreenGizmoHoverValid = valid;
  }

  /// M2.2 test seam: the gizmo frame that the last presentation render built
  /// and submitted. Reports the two-pass split and the pixel-space handle
  /// geometry so a native gate can verify the depth-aware path instead of the
  /// removed screen-space overlay.
  struct ScreenGizmoProbe {
    bool valid = false;
    float originX = 0.0f;
    float originY = 0.0f;
    float tipX[3]{};
    float tipY[3]{};
    bool axisVisible[3]{};
    uint32_t visibleLines = 0;
    uint32_t occludedLines = 0;
    float occludedAlpha = 1.0f;
    bool visiblePassDepthTested = false;
    bool occludedPassDepthTested = true;
    int32_t hoveredAxis = -1;
    bool centerHovered = false;
    /// v1.65: custom native gizmo (op 128) evidence.
    bool customGizmoEnabled = false;
    uint32_t customSegments = 0;
    int32_t customActiveId = -1;
  };
  ScreenGizmoProbe ScreenGizmoProbeForTesting() const noexcept {
    return m_ScreenGizmoProbe;
  }
  /// v1.65: custom extension gizmo presentation state (op 128). Coordinates
  /// are normalized handle-space offsets drawn in the depth-aware two-pass
  /// screen-gizmo path.
  void SetProductionCustomGizmo(
      const Engine::Editor::ScreenGizmoCustomGizmo &custom) {
    m_ProductionCustomGizmo = custom;
  }
  const Engine::Editor::ScreenGizmoCustomGizmo &
  ProductionCustomGizmo() const {
    return m_ProductionCustomGizmo;
  }
   /// P6-1B B5-G4: internal bridge access to the single production renderer.
   MeshRenderer *GetProduction3DMeshRenderer() const {
     return m_Production3DMeshRenderer.get();
   }
    const EditorCamera *GetProduction3DCamera() const {
      return m_Production3DCamera.get();
    }
    EditorCamera *GetProduction3DCameraMutable() {
      return m_Production3DCamera.get();
    }
  void SetProductionCameraInput(const EditorCameraInput &input) { m_ProductionCameraInput = input; }

  using ProductionDebugDrawCallback =
      std::function<void(Engine::Rendering::DebugDraw::DebugDraw &)>;
  void SetProductionDebugDrawCallback(ProductionDebugDrawCallback cb) {
    m_ProductionDebugDrawCallback = std::move(cb);
  }

  // TAA (9.282): opt-in temporal resolve for production frames
  // (default off keeps pixel goldens stable). When enabled and running
  // on the Normal/Rendered channels, the mesh pass gets a jittered
  // projection and the resolve replaces FXAA for that frame.
  bool ProductionTaaEnabled() const { return m_ProductionTaaEnabled; }
  void SetProductionTaaEnabled(bool enabled) { m_ProductionTaaEnabled = enabled; }
  bool RenderProductionTaaPost(uint32_t targetWidth, uint32_t targetHeight,
                               const Mat4& inverseViewProj,
                               const Mat4* prevViewProj,
                               uint32_t depthTexture,
                               uint32_t velocityTexture);

  // Bloom (9.298): opt-in via r_bloom (default off keeps pixel goldens
  // stable). Half-res dual-Kawase chain with the post_bloom_* shaders.
  bool ProductionBloomEnabled() const { return m_ProductionBloomEnabled; }
  void SetProductionBloomEnabled(bool enabled) { m_ProductionBloomEnabled = enabled; }
  /// LDR-space bright threshold, clamped to [0,1] (values are the
  /// presentation buffer's, which is 0..1 per channel).
  float ProductionBloomThreshold() const { return m_ProductionBloomThreshold; }
  void SetProductionBloomThreshold(float threshold);
  /// Additive strength, clamped to [0,5].
  float ProductionBloomIntensity() const { return m_ProductionBloomIntensity; }
  void SetProductionBloomIntensity(float intensity);
  bool RenderProductionBloomPost(uint32_t targetWidth, uint32_t targetHeight);

  // AA selection (9.283): the PerformanceWindow AA-type combo drives
  // these. The mode is DERIVED from the two flags (TAA wins over FXAA)
  // so the console (r_taa) and the UI can never disagree.
  AAType ProductionAAType() const;
  void SetProductionAAType(AAType type);
  bool ProductionFxaaEnabled() const { return m_ProductionFxaaEnabled; }
  void SetProductionFxaaEnabled(bool enabled) { m_ProductionFxaaEnabled = enabled; }

  // Physics debug-draw adapters (9.256): owned here because the
  // production DebugDraw collector lifetime is owned here. The Play
  // owner (EditorSession) installs these pointers into the physics
  // runtimes; buffered segments replay inside the overlay window.
  IPhysicsDebugDraw *GetPhysicsDebugDraw2D() {
    return m_PhysicsDebugDraw2DAdapter.get();
  }
  IPhysicsDebugDraw3D *GetPhysicsDebugDraw3D() {
    return m_PhysicsDebugDraw3DAdapter.get();
  }

  // VP5: production world grid drawn through the depth-tested DebugDraw pass.
  void SetProductionGridConfig(bool visible, float baseCellSize, float opacity,
                               int32_t plane = 0);
  /// Op-31 arg1: bit0 local axes, bits1..2 tool, bit4 View, bit5 primary
  /// pivot, bit6 3D-cursor pivot.
  void SetProductionGizmoFlags(int32_t flags) { m_ProductionGizmoFlags = flags; }
  void SetProductionCursorPosition(const Vec3 &position) {
    m_ProductionCursorPosition = position;
  }
  void SetProductionGizmoBasis(const Vec3 &x, const Vec3 &y, const Vec3 &z,
                               bool valid) {
    m_ProductionGizmoBasisX = x;
    m_ProductionGizmoBasisY = y;
    m_ProductionGizmoBasisZ = z;
    m_ProductionGizmoBasisValid = valid;
  }
  bool ProductionGridVisible() const { return m_ProductionGridVisible; }
  float ProductionGridBaseCellSize() const { return m_ProductionGridBaseCellSize; }
  float ProductionGridOpacity() const { return m_ProductionGridOpacity; }

  // VP6: production editor overlays.
  // bit0 origin, bit1 mesh bounds, bit2 colliders, bit3 camera frustums,
  // bit4 light proxies, bit5 hides the selection outline, bit6 vertex normals,
  // bit7 parent/child relationship lines, bit8 empty-object markers, bit9
  // tangents, bit10 UV seams, bit11 skeleton bones, bit12 vertex weights. The
  // mask travels through the existing op-77 payload; no ABI structure or
  // op-count change.
  void SetProductionOverlays(uint32_t mask) { m_ProductionOverlayMask = mask; }
  uint32_t ProductionOverlayMask() const { return m_ProductionOverlayMask; }

  // v1.47: filter the weight overlay (bit 12) to a single bone by name. Empty
  // means "max influence" (the v1.46 behaviour). The renderer only reads this
  // when the weight bit is set, so selecting a bone never changes other
  // overlays.
  void SetProductionWeightBoneName(std::string name) {
    m_ProductionWeightBoneName = std::move(name);
  }
  const std::string& ProductionWeightBoneName() const {
    return m_ProductionWeightBoneName;
  }
  // Unique, sorted bone names from every visible SkinningComponent in the
  // scene. Used by the bridge to populate the weight-bone picker.
  std::vector<std::string> CollectSkinningBoneNames(const Scene &scene) const;
  // v1.37: presentation style for the debug overlays. Opacity and tint
  // multiply every overlay color; markerScale only grows/shrinks the
  // screen-constant icon crosses (empty markers, camera body, light cross).
  // Geometry such as bounds and frusta is never scaled, so the overlay keeps
  // reporting real authored dimensions.
  void SetProductionOverlayStyle(float opacity, float tintR, float tintG,
                                 float tintB, float markerScale,
                                 float lineWidth = 1.0f);
  float ProductionOverlayOpacity() const { return m_ProductionOverlayOpacity; }
  float ProductionOverlayTintR() const { return m_ProductionOverlayTintR; }
  float ProductionOverlayTintG() const { return m_ProductionOverlayTintG; }
  float ProductionOverlayTintB() const { return m_ProductionOverlayTintB; }
  float ProductionOverlayMarkerScale() const {
    return m_ProductionOverlayMarkerScale;
  }
  float ProductionOverlayLineWidth() const {
    return m_ProductionOverlayLineWidth;
  }

  // UI-EC EC-05 (ABI v1.26): render mode for the production 3D mesh pass only.
  // It is applied around RenderProduction3DFrame's visible-mesh draw and reset
  // before the Object-ID pick pass, so wireframe can never hollow out picking.
  /// Set the production 3D view mode. Returns false and leaves the previous
  /// mode untouched when the mode has no production shader/post consumer
  /// (same supported set as r_debug and the EngineHost boundary).
  bool SetProductionViewMode(ViewMode mode) {
    if (!IsSupportedViewModeValue(static_cast<int32>(mode))) return false;
    m_ProductionViewMode = mode;
    return true;
  }
  ViewMode ProductionViewMode() const { return m_ProductionViewMode; }

  // E2.2 (ABI v1.42): screen-space AO for the Shaded channel. The depth
  // curvature pass already backs the Cavity/AO debug modes; enabling SSAO
  // reuses it as a multiply composite on ViewMode::Normal without changing the
  // debug channels. Strength is applied inside the cavity shader.
  void SetProductionSSAO(bool enabled, float strength) {
    m_ProductionSSAOEnabled = enabled;
    m_ProductionSSAOStrength = strength;
  }
  bool ProductionSSAOEnabled() const { return m_ProductionSSAOEnabled; }
  float ProductionSSAOStrength() const { return m_ProductionSSAOStrength; }

  // Shadow mapping (ABI v1.53): single-cascade depth pass rendered from
  // the fixed production light direction when enabled and a valid GL
  // shadow mapper was created during production initialization.
  void SetProductionShadowEnabled(bool enabled);
  // v1.57: filmic exposure for the Rendered view mode. Cached so a value set
  // before lazy MeshRenderer initialization is applied when it is created.
  // Returns false and leaves the previous value unchanged for non-finite or
  // out-of-range input (same [0.05, 16] range as the EngineHost op-116 bound).
  bool SetProductionExposure(float exposure);
  float ProductionExposure() const { return m_ProductionExposure; }
  bool ProductionShadowEnabled() const { return m_ProductionShadowEnabled; }
  bool ProductionPostFxEnabled() const { return m_PostFxEnabled; }
  // Build the production shadow config from current engine settings
  // (clamped); shared by initial setup and settings hot-reload.
  Rendering::ShadowMapperConfig BuildProductionShadowConfig() const;
  // Apply loaded graphics settings to live state (vsync, fps cap,
  // postfx gate, render scale; optionally re-initialize the shadow mapper
  // for size/cascade/distance changes). MSAA samples and render scale apply
  // lazily via EnsureProductionMsaaTarget's cache key (render scale uses a
  // single-sample offscreen target when MSAA is off).
  void ApplyEngineSettings(bool reinitializeShadow);
  bool ProductionShadowValid() const;
  uint32_t ProductionShadowMapSize() const;
  // Frame-rate cap from settings (0 = uncapped); applied by sleeping
  // the remainder of the frame budget at the end of Run()'s loop.
  int32_t ProductionTargetFpsCap() const { return m_TargetFpsCap; }
  /// Set the FPS cap (console); clamps [0,1000], updates EngineSettings and
  /// persists to the active settings path. Settings reload remains authoritative.
  void SetProductionTargetFpsCap(int32_t cap);
  int32_t ProductionDrawCallLimit() const { return m_DrawCallLimit; }
  /// Set the per-frame draw-call budget (0 = unlimited, clamped to
  /// [0, 100000]); persists to active settings and applies to the live context.
  void SetProductionDrawCallLimit(int32_t limit);
  /// Transient camera mouse sensitivity / Y inversion (console
  /// cl_sensitivity/cl_invert). Applied live to the editor camera
  /// and (when created) the production 3D camera; cached across
  /// production-camera (re)creation.
  void SetProductionCameraSensitivity(float sensitivity);
  float ProductionCameraSensitivity() const { return m_CameraSensitivity; }
  void SetProductionCameraInvertY(bool invert);
  bool ProductionCameraInvertY() const { return m_CameraInvertY; }

  /// MSAA sample count snapped to {0,2,4,8} (console); updates
  /// EngineSettings and persists to the active settings path.
  /// EnsureProductionMsaaTarget's cache key includes the sample
  /// count, so the next frame rebuilds the target at the new tier;
  /// render scale still resolves through a single-sample target at 0.
  void SetProductionMsaaSamples(int32_t samples);
  int32_t ProductionMsaaSamples() const;
  /// VSync state; updates EngineSettings and persists to the active
  /// settings path, applied live when a window exists.
  /// Returns true when applied to a window (false headless: stored only).
  bool ProductionVSyncEnabled() const { return m_VSyncEnabled; }
  bool SetProductionVSync(bool enabled);
  /// Transient cursor visibility (console cl_showmouse); returns
  /// true when applied to a live window (false headless: stored only,
  /// applied at window creation).
  bool ProductionCursorVisible() const { return m_CursorVisible; }
  bool SetProductionCursorVisible(bool visible);
  /// In-game crosshair overlay state (drawn during Play in the ImGui frame).
  bool ProductionCrosshairEnabled() const { return m_CrosshairEnabled; }
  const std::string& ProductionCrosshairStyle() const {
    return m_CrosshairStyle;
  }
  void SetProductionCrosshairEnabled(bool enabled) {
    m_CrosshairEnabled = enabled;
  }
  bool SetProductionCrosshairStyle(const std::string& style);
  /// Set window size (console r_resolution), clamped to [320,16384] x
  /// [200,16384] and persisted to EngineSettings; returns true when
  /// applied to a live window (false headless: stored, used at next
  /// window creation). Values <= 0 are rejected and leave state unchanged.
  bool SetProductionWindowSize(int32_t width, int32_t height);
  void ProductionWindowSize(int32_t* outWidth, int32_t* outHeight) const;
  /// Toggle fullscreen on the live window; false when headless/no window.
  bool ToggleProductionFullscreen();
  /// Set fullscreen on/off on the live window; false when headless/no window.
  bool SetProductionFullscreen(bool fullscreen);
  bool ProductionFullscreen() const {
    return m_Window && m_Window->IsFullscreen();
  }
  /// Connected monitor count reported by the live window (0 headless).
  int32_t ProductionMonitorCount() const;
  /// Effective fullscreen monitor index (clamped to [0, 15], falls back
  /// to the primary monitor when the configured index exceeds the count).
  int32_t ProductionFullscreenMonitor() const;
  /// Select the fullscreen monitor (0..15, within connected count when a
  /// window is live); applies immediately when already fullscreen and
  /// persists to the active settings file.
  bool SetProductionFullscreenMonitor(int32_t monitorIndex);
  float ProductionRenderScale() const { return m_RenderScale; }

  // ── Hi-Z occlusion (gated; default off = zero behavior change) ──
  // When enabled, the production 3D frame builds a linearized-depth
  // pyramid from the presentation depth texture (full-frame, main
  // camera only) and MeshRenderer's main pass queries it through a
  // callback. Queries use the previous frame's pyramid. Camera-
  // override and pane (viewport-rect) frames suppress queries.
  void SetProductionHiZEnabled(bool enabled);
  bool ProductionHiZEnabled() const { return m_ProductionHiZEnabled; }
  bool ProductionHiZReady() const;
  /// Objects culled by Hi-Z in the last production frame (0 when the
  /// renderer does not exist yet).
  uint32_t ProductionHiZCulledCount() const;
  bool ProductionHiZOccluded(float nearestForwardDepth, float ndcMinX,
                             float ndcMinY, float ndcMaxX, float ndcMaxY);

  // ── Production GPU particles (9.337, opt-in; default off) ──
  // Uses the production GL46 RHI device: compute update + instanced
  // billboards rendered into the active presentation target for the main
  // frame, quad panes and camera-override (Game View) frames. Callers gate
  // Update to once per host frame via advanceParticles.
  bool ConfigureProductionParticles(const GPUParticleConfig& config);
  void SetProductionParticlesEnabled(bool enabled) {
    m_ProductionParticlesEnabled = enabled;
  }
  bool ProductionParticlesEnabled() const {
    return m_ProductionParticlesEnabled;
  }
  bool ProductionParticlesReady() const;
  uint32_t ProductionParticleActiveCount() const;
  void SpawnProductionParticles(uint32_t count);
  GPUParticleSystem* GetProductionParticles() {
    return m_ProductionParticles.get();
  }

  // ── Production audio (canonical IAudioEngine, Stack 2) ──
  // Owned by the "Audio" subsystem (Resources phase; skipped when
  // headless, fail-soft when no device). Null until InitAudio runs;
  // non-null but uninitialized when device open failed.
  IAudioEngine* GetAudioEngine() { return m_AudioEngine.get(); }
  bool ProductionAudioReady() const;
  // Sanitized settings gains: master is applied to the IAudioEngine;
  // music/sfx are applied to PlayProductionOneShot bus gains and cached
  // for diagnostics.
  float ProductionAudioMasterVolume() const { return m_AudioMasterVolume; }
  float ProductionAudioMusicVolume() const { return m_AudioMusicVolume; }
  float ProductionAudioSfxVolume() const { return m_AudioSfxVolume; }
  int32_t ProductionAudioChannels() const { return m_AudioChannels; }

  /// Sanitize raw audio settings: non-finite volumes fall back to the
  /// per-field defaults, finite volumes clamp to [0,1]; channels fall
  /// back to 32 when non-positive and clamp to <= 512.
  static EngineSettings::Audio SanitizeAudioSettings(
      const EngineSettings::Audio& in);

  /// Map (sanitized) settings to AudioSystem bus gains for PlayOneShot.
  static Audio::AudioBusGains BusGainsFromSettings(
      const EngineSettings::Audio& in);
  Audio::AudioBusGains ProductionAudioBusGains() const {
    return BusGainsFromSettings(m_EngineSettings.GetAudio());
  }

  /// Play a one-shot through the owned audio engine with the cached
  /// bus gains. Returns false when audio is not ready, the one-shot
  /// channel limit is reached, or AudioSystem fails to start a source.
  bool PlayProductionOneShot(AudioClip& clip, Audio::AudioBus bus,
                             const Vec3& position = Vec3(0.0f, 0.0f, 0.0f),
                             float volume = 1.0f);

  // Live audio controls for the console: volume set clears mute and both
  // update EngineSettings and persist to the active settings path; mute
  // remembers the pre-mute volume. Settings reload remains authoritative.
  void SetProductionAudioMasterVolume(float volume);
  void SetProductionAudioMuted(bool muted);
  bool ProductionAudioMuted() const { return m_AudioMuted; }
  /// Shut down and re-initialize the audio subsystem; returns the
  /// resulting readiness (false when headless or no device).
  bool RestartProductionAudio();

  /// Render-target size under a render scale: round(w*scale) clamped
  /// to >= 1px per axis. Non-finite or non-positive scale means 1.0
  /// (identity), matching ApplyEngineSettings' sanitation.
  static void ScaledRenderSize(uint32_t width, uint32_t height,
                               float scale, uint32_t* outWidth,
                               uint32_t* outHeight);

  // E2.3 image-based lighting. The baker loads a real Radiance .hdr, converts
  // it to a cubemap, and bakes irradiance/prefilter/BRDF LUT on the production
  // GL context. If the asset or GPU path is unavailable the renderer keeps the
  // single-ambient fallback and ProductionIBLActive() stays false.
  bool ProductionIBLActive() const;
  bool ProductionIBLEnabled() const { return m_ProductionIBLEnabled; }
  bool ProductionIBLBaked() const { return m_ProductionIBLBaked; }
  /// The Radiance HDR the baker attempted to load, even when baking failed.
  /// Empty until the production 3D path has initialized.
  const std::string& ProductionIBLSourcePath() const {
    return m_ProductionIBLSourcePath;
  }
  void SetProductionIBLEnabled(bool enabled);
  /// v1.48: rebakes IBL from a new Radiance HDR source. Runs on the runtime
  /// thread with a current GL context. Returns false when the bake failed;
  /// the attempted path is still recorded so the environment state reports
  /// it honestly and the renderer falls back to the single ambient term.
  bool SetProductionIBLSourcePath(const std::string& path);

  /// v1.49: renders the preview sphere with an explicit material binding
  /// into a small offscreen target and reads back RGBA (bottom-up GL rows).
  /// Caller brackets the GL context like the presentation readback. The
  /// shared production renderer keeps its lights/ambient; only its camera
  /// matrices are swung to the preview camera (the next production frame
  /// re-sets them), and the preview binding/GPU mesh are removed afterwards.
  bool RenderMaterialPreview(
      class IRenderContext& context,
      const std::shared_ptr<const AssetImport::MeshMaterialBinding>& binding,
      float yawDegrees, std::vector<uint8_t>& outRgba, uint32_t& outWidth,
      uint32_t& outHeight);

  /// v1.50: bakes one light probe by rendering the scene from its position
  /// into a six-face atlas (128px tiles) on the production renderer. The
  /// capture stays on the GPU keyed by scene entity id; shading consumption
  /// is not wired yet, so this reports capture state only.
  bool BakeLightProbe(class Scene& scene, class GameObject* probeObject,
                      class IRenderContext& context);
  bool ProductionLightProbeBaked(uint64_t sceneEntityId) const;

  /// v1.51: builds the flat-ground navmesh grid from mesh world AABBs and
  /// answers BFS path queries over it. Bake state is GPU-session-local.
  bool BakeNavMesh(class Scene& scene, float cellSize = 0.5f,
                   float agentRadius = 0.35f, float agentHeight = 1.8f);
  bool FindNavMeshPath(const Vec3& from, const Vec3& to,
                       std::vector<Vec3>& outPath);
  bool ProductionNavMeshBuilt() const { return m_NavMesh.built; }
  uint32_t ProductionNavMeshWalkableCells() const {
    return m_NavMesh.walkableCells;
  }
  const std::vector<Vec3>& ProductionNavMeshPath() const {
    return m_NavMesh.lastPath;
  }

  // P4-E Gate B: RenderGraph production path opt-in flag.
  // Default false: Direct Renderer path is used.
  void SetProductionUseRenderGraph(bool v) { m_ProductionUseRenderGraph = v; }
  bool ProductionUseRenderGraph() const { return m_ProductionUseRenderGraph; }
  /// G5 test observation: whether the last 3D frame actually executed RenderGraph.
  bool LastProductionUsedRenderGraph() const {
    return m_LastProductionUsedRenderGraph;
  }

  // P4-E Gate B: presentation render-target FBO id, set by EngineHost each frame.
  void SetProductionRenderTargetFbo(uint32_t fboId) {
    m_ProductionRenderTargetFbo = fboId;
  }
  uint32_t ProductionRenderTargetFbo() const { return m_ProductionRenderTargetFbo; }

  // Screen-space Cavity/AO reads the presentation depth attachment as a
  // sampleable texture. EngineHost passes the FBO's depth texture id each
  // frame; 0 disables the post-process (e.g. an interop target without depth).
  void SetProductionRenderTargetDepthTexture(uint32_t textureId) {
    m_ProductionRenderTargetDepthTexture = textureId;
  }
  uint32_t ProductionRenderTargetDepthTexture() const {
    return m_ProductionRenderTargetDepthTexture;
  }

  // Surface generation travels with the RenderGraph execution ticket so the
  // bridge can prove that graph work for a retired surface has completed.
  void SetProductionSurfaceGeneration(uint64_t generation);
  Rendering::GraphRetirementTicket GetProductionGraphRetirementTicket() const;

  /// HRC-3 D3：production pick pass 开关（默认**关闭**）
  ///
  /// D3 Step 2 冻结的 U2 语义是「pick-ID pass **仅当存在 pending request** 时运行」。
  /// 目前还没有任何请求通道（属于后续的 D3 ABI mini-contract），因此默认必须关闭：
  /// 每帧无条件跑 ID pass 既是纯浪费，实测还会在当前 production teardown 路径上挂起。
  /// 真正的按需触发由后续 ABI 负责；在此之前只有 native 证明夹具显式打开它。
  void SetProductionPickPassEnabled(bool enabled) noexcept {
    m_ProductionPickPassEnabled = enabled;
  }
  bool IsProductionPickPassEnabled() const noexcept {
    return m_ProductionPickPassEnabled;
  }
  void SetProduction3DPickEnabled(bool enabled) noexcept {
    m_Production3DPickEnabled = enabled;
  }

  /// VP3-C: native-only hover state. Never touches the pick request capacity.
  void SetHoverHighlightEntity(uint32_t entityId) noexcept {
    m_HoverHighlightEntityId = entityId;
  }
  uint32_t HoverHighlightEntityIdForTesting() const noexcept {
    return m_HoverHighlightEntityId;
  }
  void RenderProductionObjectIdHighlight(uint32_t pickTextureId,
                                         uint32_t targetFbo,
                                         uint32_t width, uint32_t height);

  /// Screen-space Cavity/AO post-process. Reads the presentation depth
  /// texture, writes an R8 AO buffer, then composites it back over the
  /// viewport (multiply for Cavity, replace for the AO debug channel).
  /// Returns false when the depth attachment is not a sampleable texture.
  bool RenderProductionCavityPost(uint32_t targetWidth, uint32_t targetHeight,
                                  const float inverseProjection[16],
                                  int32_t viewportX, int32_t viewportY,
                                  uint32_t viewportWidth, uint32_t viewportHeight,
                                  bool replaceColor, float strength = 1.0f);
  /// FXAA over the resolved presentation color (Shaded/Rendered channels
  /// only, full-frame only). Returns false when unavailable; callers keep
  /// the unfiltered frame.
  bool RenderProductionFxaaPost(uint32_t targetWidth, uint32_t targetHeight);
  /// Executable observation: the last 3D frame actually ran the Cavity/AO
  /// post-pass. False when the view mode was not Cavity/AO/SSAO-shaded, or the
  /// pass was skipped because the depth attachment is not sampleable.
  bool LastProductionAOPostRanForTesting() const noexcept {
    return m_LastProductionAOPostRan;
  }
  // The outline selection set is uploaded as an SSBO, so it is no longer
  // bounded by a uniform-array limit. Only the gizmo pivot solver still caps
  // its median input; that cap is unrelated to how many objects can be
  // outlined.
  static constexpr uint32_t kMaxSelectionHighlightPivots = 64;
  void SetSelectionHighlightObjectIds(const std::vector<uint32_t>& objectIds);
  uint32_t SelectionHighlightCountForTesting() const noexcept {
    return m_SelectionHighlightCount;
  }
  /// True when the last outline frame resolved membership through the R8
  /// selection mask instead of the fragment-side SSBO search.
  bool LastSelectionMaskUsedForTesting() const noexcept {
    return m_LastSelectionMaskUsed;
  }
  /// Number of fullscreen R8 mask rebuilds. A static pick attachment and an
  /// unchanged selection reuse the previous mask texture.
  uint32_t SelectionMaskBuildCountForTesting() const noexcept {
    return m_SelectionMaskBuildCount;
  }






  // ── 访问器 ──
  IGraphicsFactory &GetFactory() { return m_Factory; }
  TextureManager &GetTextureManager() { return m_TextureManager; }
  IWindow &GetWindow() { return *m_Window; }
  /// Host-owned render context for headless hosts (EngineHost). When no
  /// IWindow is attached, GetRenderContext() resolves to this pointer so
  /// draw-call budgets, stats sinks and console queries use the live context.
  void SetExternalRenderContext(IRenderContext *context) {
    m_ExternalRenderContext = context;
    if (m_ExternalRenderContext) {
      m_ExternalRenderContext->SetDrawCallLimit(
          static_cast<uint32>(m_DrawCallLimit));
    }
  }
  IRenderContext *GetRenderContext() {
    return m_Window ? m_Window->GetContext() : m_ExternalRenderContext;
  }

  // ── Phase 7: Viewport FBO readback ──
  ViewportPanel& GetViewportPanel() { return m_ViewportPanel; }
  MemoryPanel& GetMemoryPanel() { return m_MemoryPanel; }
  const MemoryPanel& GetMemoryPanel() const { return m_MemoryPanel; }

  // ── 循环模式控制 ──
  LoopMode GetLoopMode() const { return m_LoopMode; }
  void SetLoopMode(LoopMode mode) { m_LoopMode = mode; }

  // ── 游戏播放状态控制（编辑器运行时切换） ──
  /** 是否处于游戏运行状态（编辑器内点击 Play/Stop 切换） */
  bool IsPlaying() const { return m_IsPlaying; }
  /**
   * @brief 设置游戏播放状态
   *
   * 进入 Play 只切换运行时标志与暂停原因，不会自动打开任何菜单页：
   * 生产编辑器由 Game Debug flyout 承担 transport 控制，独立游戏通过
   * GetMenuManager().NavigateTo(...) 自行拥有标题/暂停流程。
   *
   * @param playing true = 进入游戏运行模式，false = 回到编辑模式
   */
  void SetPlaying(bool playing);

  /** 运行时菜单（供子类配置文案、设置回调和持久化路径）。 */
  MenuManager& GetMenuManager() { return m_MenuManager; }
  const MenuManager& GetMenuManager() const { return m_MenuManager; }

  /** 引擎级暂停原因集合。 */
  PauseController& GetPauseController() { return m_PauseController; }
  const PauseController& GetPauseController() const { return m_PauseController; }

  /** 当前模拟是否被菜单、控制台或其它原因冻结。 */
  bool IsSimulationPaused() const;

  /**
   * @brief 获取渲染插值因子（Fixed 模式下用于视觉平滑）
   * @return 0~1 的插值 alpha，非 Fixed 模式返回 1.0f
   */
  float32 GetRenderAlpha() const { return m_RenderAlpha; }

  // ============================================================
  // 混合驱动 API — 每个子系统可注册独立的更新策略
  // ============================================================

  /**
   * @brief 注册一个可独立配置更新策略的子系统
   *
   * @param name     子系统名称（调试/日志用）
   * @param updateFn 更新回调 void(float32 dt)
   * @param config   更新策略配置
   * @return 子系统 ID（用于取消注册 / MarkDirty）
   *
   * 示例：
   * @code
   *   // 物理：固定步长
   *   RegisterUpdateSubsystem("Physics",
   *       [this](float32 dt) { m_World.Step(dt); },
   *       SubsystemConfig::Fixed(1.0f/60.0f)
   *   );
   *
   *   // 粒子：限频 30Hz
   *   RegisterUpdateSubsystem("Particles",
   *       [this](float32 dt) { m_Particles.Update(dt); },
   *       SubsystemConfig::Throttled(30.0f)
   *   );
   *
   *   // 音频：后台继续运行
   *   RegisterUpdateSubsystem("Audio",
   *       [this](float32 dt) { m_Audio.Update(dt); },
   *       SubsystemConfig::Default().WithBackground(true)
   *   );
   * @endcode
   */
  uint32 RegisterUpdateSubsystem(const std::string& name,
                                  std::function<void(float32)> updateFn,
                                  const SubsystemConfig& config = {});

  /**
   * @brief 取消注册一个更新子系统
   * @param id RegisterUpdateSubsystem 返回的 ID
   */
  void UnregisterUpdateSubsystem(uint32 id);

  /**
   * @brief 标记一个 EventDriven 子系统需要更新
   * @param id 子系统 ID
   *
   * 在事件回调中调用，例如：
   *   MarkSubsystemDirty(m_AudioSubsystemId);
   */
  void MarkSubsystemDirty(uint32 id);

  // ── 控制台集成 ──
  /** 设置全局控制台面板指针（用于 ~ 键切换和输入阻塞） */
  static void SetConsolePanel(ConsolePanel* panel) { s_ConsolePanel = panel; }
  /** 获取全局控制台面板指针 */
  static ConsolePanel* GetConsolePanel() { return s_ConsolePanel; }

protected:
  /**
   * @brief 注册自定义子系统（由子类在构造时调用）
   *
   * @param name    子系统名称
   * @param phase   所属阶段
   * @param init    初始化回调
   * @param shutdown 可选关闭回调
   */
  void RegisterSubsystem(std::string name, SubsystemPhase phase,
                         std::function<bool()> init,
                         std::function<void()> shutdown = nullptr);

  // ── 可被子类重写的生命周期方法 ──
  /** 在所有系统初始化完成后调用 */
  virtual void OnStartup() {}
  /** 每帧更新 */
  virtual void OnUpdate(float32 dt) { (void)dt; }
  /** 每帧渲染 */
  virtual void OnRender() {}
  /** 每帧 UI 构建（在 Begin/End 之间调用，仅在 UI 可见时执行） */
  virtual void OnImGui() {}

  // ── 引擎成员（protected 供子类访问） ──
  // 注意：成员析构顺序 = 声明顺序的反序。
  // m_SubsystemAllocator 必须在 m_SubsystemManager 之后析构，
  // 因为 SubsystemManager::Shutdown() 中注册的 lambda 可能引用
  // StackAllocator 分配的内存，如果在 SubsystemManager 析构前
  // 释放内存池会导致 use-after-free。
  // 所以 m_SubsystemAllocator 声明在 m_SubsystemManager 之前。
  StackAllocator m_SubsystemAllocator{256 * 1024}; // 256KB 连续内存池
  IGraphicsFactory &m_Factory;
    std::unique_ptr<class IWindow> m_Window;
  IRenderContext *m_ExternalRenderContext = nullptr;
    TextureManager m_TextureManager;
  std::shared_ptr<class Shader> m_Shader;
  std::shared_ptr<class VertexArray> m_VAO;
  std::shared_ptr<class Texture> m_Texture;
  OrthographicCamera m_Camera; // 直接成员，零动态分配
  PerformanceWindow m_PerfWindow;
  MemoryPanel m_MemoryPanel;
  MenuManager m_MenuManager;
  PauseController m_PauseController;

      /** 视口面板（编辑器嵌入） */
  ViewportPanel m_ViewportPanel{"Viewport"};

  /** 编辑器相机 */
  EditorCamera m_EditorCamera;

  /** 是否处于游戏运行状态（编辑器 Play/Stop 控制） */
  bool m_IsPlaying = false;

  /** 是否由 Application::Run() 自动绘制性能窗口。设为 false 可交给 Editor 管理
   */
  bool m_DrawPerformanceWindow = true;
  bool m_RenderDefaultQuad = true;

  /**
   * @brief 是否使用 EngineEditor 自管理的 DockSpace 布局。
   * 设为 true 时，Application::Run() 中的 DockspaceBuilder 会被跳过，
   * 由 EngineEditor::OnImGui() 自行创建全屏 DockSpace 窗口（含内嵌菜单栏）。
   * 适用于集成了 EngineEditor 的编辑器应用。
   */
  bool m_UseEngineEditorDockspace = false;

  // ── 混合驱动调度内部锁 ──
  bool m_InsideDispatch = false;

  // ── 菜单切换键的物理边沿状态（忽略 GLFW_REPEAT） ──
  bool m_MenuEscapeDown = false;
  bool m_MenuEnterDown = false;
  bool m_MenuSpaceDown = false;

private:
  // ── 引擎内置初始化步骤 ──
  bool InitWindow();
  bool InitCamera();
  bool InitUI();
  bool InitShader();
  bool InitVertexData();
  bool InitAudio();
  void ShutdownAudio();
  void ApplyAudioSettingsToEngine();
  void WireMenuManagerCallbacks();
  void ApplyFullscreenToWindow(bool fullscreen);
  bool TryBeginProductionDrawCall();
  void DrawCrosshairOverlay();
  /// Persist live display/settings mutations to the active settings file
  /// (startup engine_settings.json or the last loaded/saved config path).
  void PersistLiveSettings();

  // ── 视口 FBO ──
  void InitViewportFBO();           // 第一次初始化
  void ResizeViewportFBO(int w, int h);  // resize 回调
  std::unique_ptr<OpenGLFramebuffer> m_ViewportFBO;
  // Declared BEFORE m_SubsystemManager on purpose: members destruct in
  // reverse declaration order, so the manager's shutdown lambdas (which
  // reset this engine via ShutdownAudio) must run while it still lives.
  std::unique_ptr<IAudioEngine> m_AudioEngine;
  SubsystemManager m_SubsystemManager;
  GladGLContext* m_GL = nullptr;   // 用于创建 FBO

  // ── 内部循环 ──
  void InternalUpdate(float32 dt);
  void InternalRender();
  uint64_t m_FrameCount = 0;

  // ── HRC-3 P1：production render 资源（惰性创建，见公开接口注释）──
  std::shared_ptr<class Shader> m_ProductionSpriteShader;
  std::shared_ptr<class SceneRenderer> m_ProductionSceneRenderer;
  std::unique_ptr<OrthographicCamera> m_ProductionCamera;
  bool m_ProductionRenderReady = false;
  uint32_t m_ProductionRenderableCount = 0;

  // P4-B C2: 3D render resources
  std::shared_ptr<class MeshRenderer> m_Production3DMeshRenderer;
  std::unique_ptr<EditorCamera> m_Production3DCamera;
  EditorCameraInput m_ProductionCameraInput{};
  std::unique_ptr<Engine::Rendering::DebugDraw::DebugDraw> m_ProductionDebugDraw;
  bool m_ProductionDebugDrawReady = false;
  ProductionDebugDrawCallback m_ProductionDebugDrawCallback;
  std::unique_ptr<Engine::Rendering::DebugDraw::PhysicsDebugDrawAdapter2D>
      m_PhysicsDebugDraw2DAdapter;
  std::unique_ptr<Engine::Rendering::DebugDraw::PhysicsDebugDrawAdapter3D>
      m_PhysicsDebugDraw3DAdapter;

  // TAA resolve state (9.282): ping-pong history at presentation size.
  std::shared_ptr<class Shader> m_ProductionTaaShader;
  bool m_ProductionTaaReady = false;
  bool m_ProductionTaaEnabled = false;
  bool m_ProductionFxaaEnabled = true;
  uint32_t m_ProductionTaaFbo[2] = {0, 0};
  uint32_t m_ProductionTaaTex[2] = {0, 0};
  uint32_t m_ProductionTaaWidth = 0;
  uint32_t m_ProductionTaaHeight = 0;
  uint32_t m_ProductionTaaHistoryIndex = 0;
  bool m_ProductionTaaHistoryValid = false;
  // Previous frame's camera matrices for TAA reprojection (9.296).
  Mat4 m_PrevViewMat;
  Mat4 m_PrevProjMat;
  bool m_PrevMatricesValid = false;

  // TAA velocity (9.310): UNJITTERED previous matrices (separate from
  // m_PrevProjMat, whose jittered semantics are unchanged) plus the
  // RG16F velocity target the pass writes.
  Mat4 m_PrevUnjitteredViewMat;
  Mat4 m_PrevUnjitteredProjMat;
  bool m_PrevUnjitteredValid = false;
  std::shared_ptr<class Shader> m_ProductionVelocityShader;
  bool m_ProductionVelocityReady = false;
  uint32_t m_ProductionVelocityFbo = 0;
  uint32_t m_ProductionVelocityTex = 0;
  uint32_t m_ProductionVelocityWidth = 0;
  uint32_t m_ProductionVelocityHeight = 0;
  const void* m_LastVelocityScene = nullptr;

  bool RenderProductionVelocityPass(
      uint32_t targetWidth, uint32_t targetHeight,
      const std::vector<class GameObject*>& objects,
      const Mat4& currProj, const Mat4& currView,
      const Mat4& prevProj, const Mat4& prevView);

  // Production bloom state (9.298): shaders in stage order
  // (extract, down, up, composite), two half-res ping-pong targets and a
  // shared FBO, plus the std140 params UBO the shaders read.
  std::shared_ptr<class Shader> m_ProductionBloomShaders[4];
  bool m_ProductionBloomReady = false;
  bool m_ProductionBloomEnabled = false;
  uint32_t m_ProductionBloomFbo = 0;
  uint32_t m_ProductionBloomTex[2] = {0, 0};
  uint32_t m_ProductionBloomWidth = 0;
  uint32_t m_ProductionBloomHeight = 0;
  uint32_t m_ProductionBloomParamsUbo = 0;
  float m_ProductionBloomThreshold = 0.8f;
  float m_ProductionBloomIntensity = 1.2f;

  bool m_ProductionGridVisible = false;
  float m_ProductionGridBaseCellSize = 1.0f;
  float m_ProductionGridOpacity = 1.0f;
  int32_t m_ProductionGridPlane = 0; // 0 XZ, 1 XY, 2 YZ
  int32_t m_ProductionGizmoFlags = 0x8 | (1 << 1); // valid flag + move tool
  Vec3 m_ProductionCursorPosition{};
  Vec3 m_ProductionGizmoBasisX{1.0f, 0.0f, 0.0f};
  Vec3 m_ProductionGizmoBasisY{0.0f, 1.0f, 0.0f};
  Vec3 m_ProductionGizmoBasisZ{0.0f, 0.0f, 1.0f};
  bool m_ProductionGizmoBasisValid = false;
  Engine::Editor::ScreenGizmoCustomGizmo m_ProductionCustomGizmo;
  uint32_t m_ProductionOverlayMask = 1u | 8u | 16u; // origin + camera + light proxies
  float m_ProductionOverlayOpacity = 1.0f;
  float m_ProductionOverlayTintR = 1.0f;
  float m_ProductionOverlayTintG = 1.0f;
  float m_ProductionOverlayTintB = 1.0f;
  float m_ProductionOverlayMarkerScale = 1.0f;
  float m_ProductionOverlayLineWidth = 1.0f;
  std::string m_ProductionWeightBoneName;
  Vec4 StyleOverlayColor(const Vec4 &color) const;
  ViewMode m_ProductionViewMode = ViewMode::Normal;
  float m_ProductionExposure = 1.0f;
  bool m_ProductionSSAOEnabled = false;
  float m_ProductionSSAOStrength = 1.0f;
  bool m_ProductionShadowEnabled = false;
  bool m_PostFxEnabled = true; // settings enablePostFX; gates FXAA post
  std::filesystem::file_time_type m_SettingsLastWrite{};
  std::string m_SettingsPath; // empty until startup load or test/config activation
  bool m_SyncingMenuManager = false;
  std::unique_ptr<Rendering::GLShadowMapper> m_ProductionShadowMapper;
  int32_t m_TargetFpsCap = 0; // settings targetFPS (0=uncapped)
  int32_t m_DrawCallLimit = 0; // settings drawCallLimit (0=unlimited)
  bool m_VSyncEnabled = true; // settings vsync / transient console state
  bool m_CursorVisible = true; // transient console cursor state
  bool m_CrosshairEnabled = true; // in-game overlay state (cl_crosshair)
  std::string m_CrosshairStyle = "cross";
  int32_t m_PendingWindowWidth = 0;  // 0 = unset (use settings size)
  int32_t m_PendingWindowHeight = 0;
  float m_CameraSensitivity = 1.0f; // transient console camera state
  bool m_CameraInvertY = false;
  float m_RenderScale = 1.0f; // settings renderScale, clamped [0.25, 2]
  // Hi-Z occlusion state (see SetProductionHiZEnabled).
  std::unique_ptr<Rendering::HiZPyramid> m_ProductionHiZ;
  bool m_ProductionHiZEnabled = false;
  bool m_ProductionHiZSuppressed = false;
  bool m_ProductionHiZCallbackInstalled = false;
  // Sanitized audio settings (see SanitizeAudioSettings); master is
  // applied to the engine, the rest are cached pending bus routing.
  float m_AudioMasterVolume = 1.0f;
  float m_AudioMusicVolume = 0.8f;
  float m_AudioSfxVolume = 1.0f;
  int32_t m_AudioChannels = 32;
  bool m_AudioMuted = false;
  float m_AudioPreMuteVolume = 1.0f;
  // Per-frame scaled MSAA dimensions (0 = scaling inactive this frame,
  // e.g. pane/viewport-rect mode or scale == 1).
  uint32_t m_ActiveRenderWidth = 0;
  uint32_t m_ActiveRenderHeight = 0;
  // Engine settings (config/engine_settings.json): shadow + MSAA tiers.
  // Loaded in InitWindow; member defaults apply headless/unloaded.
  EngineSettings m_EngineSettings;
  bool m_ProductionIBLEnabled = true;
  std::shared_ptr<Rendering::IBLBaker> m_ProductionIBLBaker;
  bool m_ProductionIBLBaked = false;
  std::string m_ProductionIBLSourcePath;
  // v1.49 material-preview sphere + offscreen target (lazily created).
  std::shared_ptr<class GameObject> m_MaterialPreviewObject;
  std::shared_ptr<class Mesh> m_MaterialPreviewSphere;
  uint32_t m_MaterialPreviewFbo = 0;
  uint32_t m_MaterialPreviewColorTex = 0;
  uint32_t m_MaterialPreviewDepthTex = 0;
  // v1.50: probe atlas environment background fill (prefiltered IBL cube).
  std::shared_ptr<class Shader> m_ProbeEnvShader;
  bool m_ProbeEnvReady = false;
  // v1.50: per-probe bake captures keyed by scene entity id.
  struct LightProbeBake {
    uint32_t fbo = 0;
    uint32_t colorTex = 0;
    uint32_t depthTex = 0;
  };
  std::unordered_map<uint64_t, LightProbeBake> m_LightProbeBakes;
  // v1.51 navmesh grid; multi-layer heights since NavMeshGrid extraction.
  NavMeshGrid m_NavMesh;
  void RenderProductionGrid(Engine::Rendering::DebugDraw::DebugDraw &draw);
  void RenderProductionOverlays(
      Engine::Rendering::DebugDraw::DebugDraw &draw,
      const std::vector<class GameObject *> &meshObjects,
      const Scene &scene);
  void RenderProductionSelectionGizmo(
      Engine::Rendering::DebugDraw::DebugDraw &draw, const Scene &scene);
  std::shared_ptr<class Shader> m_Production3DShader;
  bool m_Production3DRenderReady = false;
  uint32_t m_Production3DRenderableCount = 0;

  // P4-E Gate B: RenderGraph production path
  bool m_ProductionUseRenderGraph = false;
  bool m_LastProductionUsedRenderGraph = false;
  uint32_t m_ProductionRenderTargetFbo = 0;
  uint32_t m_ProductionRenderTargetDepthTexture = 0;
  // MSAA resolve target (lazily sized to the presentation target): the
  // mesh pass renders here and blits color+depth into the presentation
  // FBO before AO/overlays/readback. 0 = single-sample fallback.
  uint32_t m_ProductionMsaaFbo = 0;
  uint32_t m_ProductionMsaaColorRb = 0;
  uint32_t m_ProductionMsaaDepthRb = 0;
  uint32_t m_ProductionMsaaWidth = 0;
  uint32_t m_ProductionMsaaHeight = 0;
  uint32_t m_ProductionMsaaSamples = 0;
  uint32_t EnsureProductionMsaaTarget(uint32_t width, uint32_t height);
  // Binds the MSAA target and clears it with the current GL clear state
  // (the host clears the presentation FBO with that state; the MSAA target
  // is never cleared by anyone else, so without this the resolve would
  // copy stale depth/color). Temporarily lifts scissor for a full clear.
  void BeginProductionMsaaTarget();
  void ResolveProductionMsaa(uint32_t width, uint32_t height);
  uint64_t m_ProductionSurfaceGeneration = 0;
  std::unique_ptr<Rendering::RenderGraph> m_ProductionRenderGraph;
  std::unique_ptr<RHI::IRHIDevice> m_ProductionRenderGraphDevice;
  RHI::IRHICommandQueue* m_ProductionRenderGraphQueue = nullptr;
  std::unique_ptr<Rendering::TransientHeap> m_ProductionTransientHeap;
  // 9.337: declared after the RHI device so reverse-order destruction
  // releases particle RHI resources before the device.
  std::unique_ptr<GPUParticleSystem> m_ProductionParticles;
  bool m_ProductionParticlesEnabled = false;
  // 9.342: non-owning RHI view over the presentation FBO's raw GL depth
  // texture for compute depth collision; recreated when the FBO texture id
  // changes and kept alive for the particle system's raw pointer.
  std::shared_ptr<RHI::IRHITexture> m_ProductionParticleDepthView;
  uint32_t m_ProductionParticleDepthViewId = 0;
  void RenderProductionParticles(const Mat4& viewProj, int32_t viewportX,
                                 int32_t viewportY, uint32_t viewportWidth,
                                 uint32_t viewportHeight);

  // ── HRC-3 D3：production pick pass 资源 ──
  // 遵循 D3 Step 2 冻结的 U1/U3：R32I attachment 1 + 专用 pick shader。
  // 与 color pass **共用同一批 RenderCommand / SpriteData / camera**，
  // 几何由同一个 sprite batch 路径光栅化 —— 两个 pass 若发生偏移，
  // ID 会静默落到错误像素上，D3-C1 明确禁止这种"看起来合理"的结果。
  std::shared_ptr<class Shader> m_ProductionPickShader;
  std::shared_ptr<class SceneRenderer> m_ProductionPickSceneRenderer;
  bool m_ProductionPickReady = false;
  std::shared_ptr<class Shader> m_ProductionMeshPickShader;
  bool m_ProductionMeshPickReady = false;
  uint32_t m_ProductionPickEntityCount = 0;
  bool m_ProductionPickPassEnabled = false;
  bool m_Production3DPickEnabled = false;
  uint32_t m_ProductionMeshPickEntityCount = 0;
  std::shared_ptr<class Shader> m_ProductionHoverHighlightShader;
  uint32_t m_HoverHighlightVao = 0;
  // Selection membership is resolved once into an R8 mask; the outline pass
  // then reads it instead of binary-searching the SSBO for every neighbour.
  std::shared_ptr<class Shader> m_ProductionSelectionMaskShader;
  uint32_t m_ProductionSelectionMaskFbo = 0;
  uint32_t m_ProductionSelectionMaskTex = 0;
  uint32_t m_ProductionSelectionMaskWidth = 0;
  uint32_t m_ProductionSelectionMaskHeight = 0;
  // The mask mirrors the Object-ID attachment plus the selection set. Both the
  // pick passes and a changed selection invalidate it; a static frame reuses
  // the previous R8 texture instead of re-rasterizing the fullscreen lookup.
  uint32_t m_ProductionSelectionMaskPickTexture = 0;
  bool m_ProductionSelectionMaskDirty = true;
  uint32_t m_SelectionMaskBuildCount = 0;
  bool m_LastSelectionMaskUsed = false;

  // P8-G9: procedural viewport backdrop (gradient + infinite XZ grid).
  std::shared_ptr<class Shader> m_ViewportGridShader;
  uint32_t m_ViewportGridVao = 0;
  bool m_ViewportGridShaderReady = false;

  // Screen-space Cavity/AO post-process resources.
  std::shared_ptr<class Shader> m_ProductionCavityShader;
  std::shared_ptr<class Shader> m_ProductionAOCompositeShader;
  uint32_t m_ProductionAOVao = 0;
  bool m_ProductionAOPostReady = false;
  std::shared_ptr<class Shader> m_ProductionFxaaShader;
  bool m_ProductionFxaaReady = false;
  uint32_t m_ProductionFxaaFbo = 0;
  uint32_t m_ProductionFxaaTex = 0;
  uint32_t m_ProductionFxaaWidth = 0;
  uint32_t m_ProductionFxaaHeight = 0;
  uint32_t m_ProductionAOFbo = 0;
  uint32_t m_ProductionAOTex = 0;
  uint32_t m_ProductionAOWidth = 0;
  uint32_t m_ProductionAOHeight = 0;
  bool m_LastProductionAOPostRan = false;
  float m_ScreenGizmoAnchorX = 0.0f;
  float m_ScreenGizmoAnchorY = 0.0f;
  bool m_ScreenGizmoAnchorValid = false;
  float m_ScreenGizmoHoverX = 0.0f;
  float m_ScreenGizmoHoverY = 0.0f;
  bool m_ScreenGizmoHoverValid = false;
  ScreenGizmoProbe m_ScreenGizmoProbe{};
  uint32_t m_HoverHighlightEntityId = 0;
  uint32_t m_SelectionHighlightCount = 0;
  // Managed selection order (primary first) feeds the gizmo pivot/basis; the
  // sorted copy feeds the fragment shader's binary search.
  std::vector<uint32_t> m_SelectionHighlightObjectIds;
  std::vector<uint32_t> m_SelectionHighlightSortedIds;
  uint32_t m_SelectionHighlightSsbo = 0;
  size_t m_SelectionHighlightSsboBytes = 0;

  LoopMode m_LoopMode = LoopMode::Variable;
  bool m_Headless = false;
  bool m_Initialized = false;
  bool m_ShutdownComplete = false;

  // ── 混合驱动调度（按名称索引 + 按 ID 索引） ──
  std::unordered_map<std::string, uint32> m_SubsystemNameMap;
  std::unordered_map<uint32, SubsystemUpdateEntry> m_SubsystemEntries;
  uint32 m_NextSubsystemId = 1000;  // 从 1000 开始，避免与零值冲突

  // ── 渲染插值因子（Fixed 模式使用） ──
  float32 m_RenderAlpha = 1.0f;

  /** InternalUpdate 内部：按配置分发更新到各子系统 */
  void DispatchSubsystemUpdates(float32 dt);

  // ── 控制台 ──
  static ConsolePanel* s_ConsolePanel;
};

} // namespace Engine
#pragma once

#include "editor_bridge/capi.h"
#include "Engine/Application.h"
#include "Engine/Editor/EditorCameraInput.h"
#include "ViewportRuntimeContract.h"
#include "Engine/Rendering/GraphRetirement.h"
#include "editor_bridge/PresentationTargetPolicy.h"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace Engine {
class Application;
class MeshRuntimeScene;
class OpenGLContext;
class OpenGLFramebuffer;
class OpenGLGraphicsFactory;
class TextureGpuCache;
namespace Content { class MeshAssetResolver; }
}

#if defined(_DEBUG) && !defined(NDEBUG)
#define ENGINE_HOST_DEBUG_CONTROL 1
#else
#define ENGINE_HOST_DEBUG_CONTROL 0
#endif
namespace EngineHostBridge { class PresentationSurfaceD3D12; }
namespace EngineHostBridge { class SharedTextureProducerD3D11; }

namespace editor_bridge {

/// C++-only hover evidence seam; no C ABI exposure.
struct ViewportHoverStateForTest {
    uint32_t hoverEntityId;
    uint32_t hoverObjectId;
    uint64_t hoverFrameId;
    uint64_t surfaceGeneration;
    uint64_t sceneGeneration;
    uint64_t queryRevision;
    float lastX;
    float lastY;
    bool inside;
    uint64_t readbackCount;
    uint64_t pickPassCount;
};

/// HRC-3 P1：production render 的**测试取证 seam** 导出标记。
///
/// 这导出的是 C++ 成员函数（mangled symbol），**不是** C ABI 入口：
/// 不新增 `EngineHost_*` 导出、不改任何结构体布局、不改既有 op 语义，
/// 因此**不构成 ABI increment**（版本递增留给 P2 的 additive Fetch op）。
/// 存在的唯一理由：P1 要求"像素确定性地不同于 clear-only 帧"必须可取证，
/// 而 P1 阶段刻意不新增 C 导出（见 docs/Editor-Avalonia-HRC3-P1P2-Contract.md §4）。
#if defined(_WIN32) && defined(EDITOR_BRIDGE_EXPORTS)
#define ENGINE_HOST_P1_TEST_SEAM __declspec(dllexport)
#else
#define ENGINE_HOST_P1_TEST_SEAM
#endif

class EditorSession;

class EngineHost {
public:
    EngineHost();
    ~EngineHost() noexcept;

    int32_t Initialize(RuntimeResult* result);
    int32_t OpenProject(const char* manifestPath,
                        const char* scenePath,
                        RuntimeResult* result);
    /// M1-A：显式 ProjectRoot 的打开入口（不做 CWD 回退）。
    int32_t OpenProjectRooted(const char* projectRoot,
                              const char* manifestPath,
                              const char* scenePath,
                              RuntimeResult* result);
    int32_t Play(int32_t assetIndex, RuntimeResult* result);
    int32_t Reload(RuntimeResult* result);
    int32_t Stop(RuntimeResult* result);
    int32_t PumpOneFrame(float requestedDtSeconds, RuntimeResult* result);
    int32_t CloseProject(RuntimeResult* result);
    int32_t Shutdown(RuntimeResult* result);
    int32_t GetLastFrameResult(RuntimeResult* result);
    int32_t SetEventCallback(EngineHostEventCallback callback, void* userData);
    int32_t GetLastDiagnostic(char* out, int32_t cap);
    int32_t GetEditorCameraState(EditorCameraState* out) const;
    ENGINE_HOST_P1_TEST_SEAM ViewportResultEnvelope GetLastViewportResult() const;
    int32_t SetEditorCameraState(const EditorCameraState& state);
    /// v1.33 additive multi-viewport camera slots. Slot 1 aliases the live
    /// editor camera; slots 2..4 are independent snapshots.
    int32_t GetViewportCameraState(uint32_t viewportId,
                                   EditorCameraState* out) const;
    int32_t SetViewportCameraState(uint32_t viewportId,
                                   const EditorCameraState& state);
    /// v1.34 additive quad-view layout. Layout 0 renders one full-frame camera;
    /// layout 1 composites the four slots into a 2x2 grid. The active slot gets
    /// live navigation input.
    int32_t SetViewportLayout(int32_t layout, int32_t activeSlot);
    int32_t GetViewportLayout(int32_t* outLayout, int32_t* outActiveSlot) const;
    /// v1.35 additive asymmetric split. Ratios must sit inside 0.1..0.9; they
    /// are stored in atomic presentation state and read by PaneRect/PaneAtPoint.
    int32_t SetViewportSplit(float splitX, float splitY);
    int32_t GetViewportSplit(float* outSplitX, float* outSplitY) const;
    int32_t GetViewportPickDetail(float x, float y,
                                  ViewportPickDetailV1* out);
    int32_t GetViewportSnapDetail(float x, float y,
                                  ViewportSnapDetailV1* out);
    int32_t GetGraphicsState(int32_t* ready, int32_t* current);
    int32_t GetGraphicsCounters(uint64_t* makeCurrent,
                                uint64_t* uncurrent);
    int32_t GetGlobalProofState(int32_t* applicationPresent,
                                int32_t* timeInitialized,
                                int32_t* sceneInitialized,
                                int32_t* jobSystemPresent,
                                int32_t* resourceManagerPresent,
                                int32_t* fileWatcherPresent);
    int32_t GetSessionProofState(EditorSessionRuntimeStats* stats);
    int32_t GetRuntimeProofState(int32_t* applicationReady,
                                   int32_t* fboReady,
                                   int32_t* sessionAttached,
                                   int32_t* readbackVerified,
                                   uint32_t* fboId,
                                   uint32_t* fboWidth,
                                   uint32_t* fboHeight,
                                   uint64_t* frameCount,
                                   uint64_t* tickCount);
    int32_t GetTeardownState(int32_t* emergencyRequested,
                             int32_t* emergencyCompleted,
                             int32_t* graphicsTeardownAttempted,
                             int32_t* graphicsTeardownSucceeded,
                             int32_t* lifecycleTimedOut);
    int32_t Dispatch(int32_t op,
                     int32_t arg0,
                     int32_t arg1,
                     const char* strArg,
                     const char* strArg2,
                     const char* strArg3,
                     const float* floatArg,
                     RuntimeResult* result);
    int32_t Fetch(int32_t op,
                  int32_t arg0,
                  const char* strArg,
                  const char* strArg2,
                  const char* strArg3,
                  uint8_t* outBuffer,
                  int32_t capacity,
                  RuntimeResult* result);
    int32_t PollPendingEdit(int64_t editId, RuntimeResult* result);
    int32_t GetPendingEditProofState(int32_t* accepted,
                                     int32_t* executed,
                                     int32_t* failed,
                                     int32_t* lastExecutedWithContextCurrent,
                                     uint64_t* lastExecutedFrameId) const;
    /// T-6-B：从进程级 LogRing 批量读取 Engine 日志（ABI v1.9）。
    /// 返回写入的记录数（0..32）；< 0 表示错误。不经过 runtime command queue。
    int32_t PollEngineLogs(uint64_t afterSequence,
                           uint8_t* outBuffer,
                           int32_t capacity,
                           EngineLogPollStatsV1* stats,
                           RuntimeResult* result);
    int32_t PollEngineLogsV2(uint64_t afterSequence,
                             uint8_t* outBuffer,
                             int32_t capacity,
                             EngineLogPollStatsV1* stats,
                             RuntimeResult* result);
    bool IsOwnerThread() const;
    bool IsCreationThread() const;
    int32_t RecordFailure(RuntimeResult* result,
                          int32_t status,
                          int32_t stage,
                          const char* diagnostic);

    // ── HRC-3 P1：production presentation（bridge 内部，**不是** C ABI 导出）──
    //
    // P1 阶段刻意不新增 C 导出（那是 P2 的 additive Fetch op）。为了让 P1 的
    // "真的画出了场景内容"可被 native contract test 取证，这里提供 C++ 内部读回：
    // 白色盒、仅测试使用，managed 侧通道留给 P2。
    ENGINE_HOST_P1_TEST_SEAM int32_t PresentationTargetWidth() const;
    ENGINE_HOST_P1_TEST_SEAM int32_t PresentationTargetHeight() const;
    ENGINE_HOST_P1_TEST_SEAM int32_t RecreatePresentationSurface(RuntimeResult* result);
    ENGINE_HOST_P1_TEST_SEAM uint64_t PresentationSurfaceGeneration() const;
    ENGINE_HOST_P1_TEST_SEAM uint32_t RetiredPresentationSurfaceCount() const;
    ENGINE_HOST_P1_TEST_SEAM uint32_t ReleasedPresentationSurfaceCount() const;
    ENGINE_HOST_P1_TEST_SEAM bool LastPickCpuCandidateForTest() const;
    ENGINE_HOST_P1_TEST_SEAM uint32_t LastPick3DObjectCountForTest() const;
    ENGINE_HOST_P1_TEST_SEAM void ViewportLayoutForTest(int32_t* layout,
                                                        int32_t* activeSlot) const;
    /// v1.34: pane rectangle in canonical top-left pixels; 0 when the layout is
    /// single (the whole frame is pane 1).
    ENGINE_HOST_P1_TEST_SEAM void ViewportPaneRectForTest(
        int32_t slot, int32_t* x, int32_t* y, int32_t* width,
        int32_t* height) const;
    /// v1.35: pane under a canonical top-left point using the live split.
    ENGINE_HOST_P1_TEST_SEAM int32_t ViewportPaneAtPointForTest(float x,
                                                                float y) const;
    ENGINE_HOST_P1_TEST_SEAM Engine::Rendering::GraphRetirementTicket
        RenderGraphRetirementTicketForTest() const;
    ENGINE_HOST_P1_TEST_SEAM uint32_t ActiveSurfaceLeaseCountForTest() const;
    ENGINE_HOST_P1_TEST_SEAM uint64_t PickLeaseAcquireCountForTest() const;
    ENGINE_HOST_P1_TEST_SEAM uint64_t PickLeaseReleaseCountForTest() const;
    ENGINE_HOST_P1_TEST_SEAM void SetHoverPointerForTest(float x, float y,
                                                         bool inside);
    ENGINE_HOST_P1_TEST_SEAM uint32_t HoverHighlightEntityIdForTest() const;
    ENGINE_HOST_P1_TEST_SEAM ViewportHoverStateForTest HoverStateForTest() const;
    ENGINE_HOST_P1_TEST_SEAM void SetSelectionSceneIdsForTest(
        const std::vector<uint64_t>& sceneEntityIds);
    ENGINE_HOST_P1_TEST_SEAM uint32_t SelectionHighlightCountForTest() const;
    ENGINE_HOST_P1_TEST_SEAM bool LastSelectionMaskUsedForTest() const;
    ENGINE_HOST_P1_TEST_SEAM uint32_t SelectionMaskBuildCountForTest() const;
    /// v1.41: true only while the D3D11/WGL shared-texture producer exists and
    /// has a live keyed-mutex texture. False hosts keep the PBO readback path.
    ENGINE_HOST_P1_TEST_SEAM bool SharedTextureAvailableForTest() const;
    /// v1.41: takes and releases the consumer side of the keyed mutex, proving
    /// the producer released the frame it published. D3D11-only, no GL access.
    ENGINE_HOST_P1_TEST_SEAM bool ConsumeSharedTextureForTest();
    /// U3.1: forces the live producer into device-lost status (2) so tests can
    /// verify the readback fallback and recovery on the next resize/probe.
    ENGINE_HOST_P1_TEST_SEAM void SimulateSharedTextureDeviceLostForTest();
    /// M2.2: the depth-aware gizmo the last presentation frame actually
    /// submitted (two passes, world-space geometry, drain of the probe is the
    /// application's own report, never a reconstruction).
    ENGINE_HOST_P1_TEST_SEAM Engine::Application::ScreenGizmoProbe
        ScreenGizmoProbeForTest() const;
    /// 取宿主内部的 runtime session。
    ///
    /// 宿主用 EditorSession(factory, app) 构造自己的 session，不经过
    /// EditorSession_Create 这个 C ABI，所以外部拿不到。没有这个口子就无法验证
    /// "宿主上报的视口尺寸驱动了 presentation target"——而那是 P1.5 的全部内容。
    /// 沿用既有的 P1 test seam 约定，不做成 C 导出（那会要求 ABI 版本递增）。
    ENGINE_HOST_P1_TEST_SEAM EditorSession* SessionForTesting() const;
    /// Test seam: true when the embedded headless Application resolves the
    /// host-owned render context (draw-call budget, sinks and stats).
    ENGINE_HOST_P1_TEST_SEAM bool ProductionRenderContextBoundForTesting() const {
        return m_Application && m_Application->GetRenderContext() != nullptr;
    }
    /// Test seam: applies the Application draw-call budget through the same
    /// path as the `r_drawcalls` console command.
    ENGINE_HOST_P1_TEST_SEAM void SetDrawCallLimitForTesting(int32_t limit) {
        if (m_Application) m_Application->SetProductionDrawCallLimit(limit);
    }
    /// Test seam: exposure currently applied on the production MeshRenderer.
    ENGINE_HOST_P1_TEST_SEAM float ProductionExposureForTesting() const;
    /// Test seam: target FPS cap applied on the embedded Application.
    ENGINE_HOST_P1_TEST_SEAM int32_t ProductionTargetFpsCapForTesting() const {
        return m_Application ? m_Application->ProductionTargetFpsCap() : 0;
    }
    /// Test seam: poll the project engine_settings.json for external edits
    /// immediately (same path the frame pump uses every 120 frames).
    ENGINE_HOST_P1_TEST_SEAM void PollProjectEngineSettingsForTesting();
    /// Test seam: toggles the same PauseReason::Physics gate used by the
    /// `phys_pause` console command on the embedded headless Application.
    ENGINE_HOST_P1_TEST_SEAM void SetRuntimePauseForTesting(bool paused);
    /// Test seam: sets the DLL-side Engine::Time scale used by the embedded
    /// runtime (test binaries also link a separate static EngineCore copy).
    ENGINE_HOST_P1_TEST_SEAM void SetTimeScaleForTesting(float scale);
    /// 上一次 production render 绘制的 renderable 数量（0 = 没有真实内容 / 未渲染）。
    uint32_t LastProductionRenderableCount() const {
        return m_LastProductionRenderableCount.load();
    }
    // P5-F1: Renderer path selection (additive, does not change ABI structs)
    void SetProductionUseRenderGraph(bool v) {
        if (m_Application) m_Application->SetProductionUseRenderGraph(v);
    }
    bool ProductionUseRenderGraph() const {
        return m_Application ? m_Application->ProductionUseRenderGraph() : false;
    }
    ENGINE_HOST_P1_TEST_SEAM void SetProductionDebugDrawCallback(
        Engine::Application::ProductionDebugDrawCallback cb);
    /// 读回 presentation target 的像素（RGBA8，行优先，左下角起 —— GL 布局）。
    /// GL 访问必须发生在 runtime 线程且 context current，因此走既有命令队列。
    /// 返回写入的字节数；失败返回 0。
    ENGINE_HOST_P1_TEST_SEAM int32_t ReadPresentationPixels(std::vector<uint8_t>& out);
    ENGINE_HOST_P1_TEST_SEAM int32_t ReadPresentationPickIdsForTest(std::vector<int32_t>& out);
    /// v1.36: shared row writer for the async PBO readback. `topLeft = false`
    /// keeps GL's bottom-up rows; `topLeft = true` reverses them into Avalonia
    /// order. C++ seam only, not a C ABI export.
    ENGINE_HOST_P1_TEST_SEAM static void CopyReadbackRows(
        const uint8_t* source, uint8_t* destination, int32_t width,
        int32_t height, bool topLeft);
    /// Slice E：待应用的 viewport 尺寸（capacity=1，**last-wins**）。
    /// `Dispatch(SET_VIEWPORT_SIZE)` 只写这里；真正生效在下一帧的
    /// current-context 窗口内、渲染之前。
    struct PendingViewportSize {
        bool active = false;
        uint32_t width = 0;
        uint32_t height = 0;
        bool forceRecreate = false;
        uint64_t requestSequence = 0;
        uint64_t viewportId = 1;
        uint64_t surfaceGeneration = 0;
        uint64_t sceneGeneration = 0;
    };

    /// v1.4 / P-1：命中实体 ID → 当前场景快照索引。
    /// 解析失败返回 `ENGINE_HOST_PICK_INDEX_NONE`（不猜测、不夹取）。
    ///
    /// **仅测试取证用**：正常调用方只读 `PickResultPacket.entity_index`，本函数
    /// 不参与生产决策。暴露为 public 是为了让失败路径（未知 id / 无场景 / 已删除）
    /// 可被直接断言，而不是只能从"某个 status 变了"间接推断。
    ENGINE_HOST_P1_TEST_SEAM uint32_t ResolveSceneIndexForEntityId(uint32_t entityId) noexcept;
    uint64_t ResolveSceneEntityIdForObjectId(uint32_t objectId) const noexcept;
    ENGINE_HOST_P1_TEST_SEAM Engine::Scene* PresentationSceneForTesting() noexcept;

    // v1.58: pure transport math, public for direct unit tests.
    ENGINE_HOST_P1_TEST_SEAM static float AdvanceTransportTime(
        float timeSeconds, float dtSeconds, float speed,
        float durationSeconds, bool loop, bool& playing);

    /// P6-1B B5-G4: native observation seam for the runtime mesh map.
    /// Returns Ready/entry key when loaded, or the cached failure status.
    ENGINE_HOST_P1_TEST_SEAM bool QueryRuntimeMeshForTesting(
        const char* guidHex, int32_t* status, uint64_t* identity,
        uint64_t* payloadDigest) const;

    /// G5: observation/injection seams for production pixel proof.
    ENGINE_HOST_P1_TEST_SEAM bool LastProductionUsedRenderGraphForTesting() const;
    ENGINE_HOST_P1_TEST_SEAM bool LastProductionAOPostRanForTesting() const;
    ENGINE_HOST_P1_TEST_SEAM uint32_t ProductionOverlayMaskForTesting() const;
  ENGINE_HOST_P1_TEST_SEAM std::string ProductionWeightBoneNameForTesting()
      const;
  ENGINE_HOST_P1_TEST_SEAM float ProductionOverlayOpacityForTesting() const;
  ENGINE_HOST_P1_TEST_SEAM float ProductionOverlayTintRForTesting() const;
  ENGINE_HOST_P1_TEST_SEAM float ProductionOverlayTintGForTesting() const;
  ENGINE_HOST_P1_TEST_SEAM float ProductionOverlayTintBForTesting() const;
  ENGINE_HOST_P1_TEST_SEAM float ProductionOverlayMarkerScaleForTesting() const;
  ENGINE_HOST_P1_TEST_SEAM float ProductionOverlayLineWidthForTesting() const;
  ENGINE_HOST_P1_TEST_SEAM bool ProductionSSAOEnabledForTesting() const;
  ENGINE_HOST_P1_TEST_SEAM float ProductionSSAOStrengthForTesting() const;
  ENGINE_HOST_P1_TEST_SEAM bool ProductionIBLActiveForTesting() const;
  ENGINE_HOST_P1_TEST_SEAM void SetProductionIBLEnabledForTesting(bool enabled);
    ENGINE_HOST_P1_TEST_SEAM void SetMeshGpuUploadFailureStageForTesting(
        int32_t stage);
    ENGINE_HOST_P1_TEST_SEAM bool QueryRuntimeMeshErrorForTesting(
        const char* guidHex, char* out, int32_t cap) const;
    ENGINE_HOST_P1_TEST_SEAM size_t GpuMeshCountForTesting() const;



private:
    struct Command {
        std::function<int32_t()> operation;
        std::promise<int32_t> completion;
        RuntimeResult* result = nullptr;
        int32_t stage = ENGINE_HOST_STAGE_BOOTSTRAP;
    };

    static constexpr int32_t kPendingEditPending = 0;
    static constexpr int32_t kPendingEditExecuted = 1;
    static constexpr int32_t kPendingEditFailed = 2;

    /// A7 pending-edit：只在 PumpOneFrame 的 current-context 窗口内执行。
    struct PendingEdit {
        int64_t id = 0;
        int32_t op = ENGINE_HOST_OP_NONE;
        int32_t arg0 = 0;
        int32_t arg1 = 0;
        int32_t state = kPendingEditPending;
        int32_t value = 0;
        uint64_t frameId = 0;
        int32_t contextCurrent = 0;
        /// HRC-3 D3：pick 坐标（D3-C2/D3-C3 的 canonical top-left 视口坐标）。
        float fx = 0.0f;
        float fy = 0.0f;
        bool regionPick = false;
        float rx0 = 0.0f;
        float ry0 = 0.0f;
        float rx1 = 0.0f;
        float ry1 = 0.0f;
        /// v1.33 selection mask: 0 box, 2 circle, 3 polygon.
        int32_t maskKind = 0;
        float circleX = 0.0f;
        float circleY = 0.0f;
        float circleRadius = 0.0f;
        std::vector<float> polygon;
        std::string diagnostic;
        /// EC-ALIGN projection payload (UTF-8 JSON), consumed on runtime thread.
        std::string text;
    };

    /// HRC-3 D3：本帧待服务的 pick 请求（在 pending-edit drain 时登记，
    /// 在同一次 PumpOneFrame 的 production render **之后**完成 readback）。
    struct PickFrameRequest {
        bool active = false;
        /// Slice E：该请求的坐标属于**旧** viewport 尺寸空间（本帧应用了 resize）。
        /// 生效时产出 `ENGINE_HOST_PICK_NOT_READY`，且**不**做 readback。
        ///
        /// 为什么必须在 native 侧断掉：同帧 resize 产出的结果会带**新** frame_id，
        /// 因此 managed 的 `result.frame_id < presentedFrameId` 判定不会拒绝它。
        bool invalidatedByResize = false;
        float x = 0.0f;
        float y = 0.0f;
        bool regionPick = false;
        float rx0 = 0.0f;
        float ry0 = 0.0f;
        float rx1 = 0.0f;
        float ry1 = 0.0f;
        /// v1.33: 0 = box (arg0=1), 2 = circle, 3 = polygon. The bbox above
        /// bounds the depth-tested readback for every shape.
        int32_t maskKind = 0;
        float circleX = 0.0f;
        float circleY = 0.0f;
        float circleRadius = 0.0f;
        /// Closed outline in canonical pixels, flattened as x0,y0,x1,y1,...
        std::vector<float> polygon;
        uint64_t requestId = 0;
        uint64_t frameId = 0;
        uint64_t requestSequence = 0;
        uint64_t viewportId = 1;
        uint64_t surfaceGeneration = 0;
        uint64_t sceneGeneration = 0;
    };

    struct RegionPickResultState {
        RegionPickResultHeader header{};
        std::vector<uint64_t> entities;
        bool present = false;
        bool fetched = false;
        bool invalidated = false;
    };

    /// VP3-C: native-owned hover state. It never touches pick capacity or
    /// the shared selection service.
    struct ViewportHoverState {
        uint32_t hoverEntityId = 0;
        uint32_t hoverObjectId = 0;
        uint64_t hoverFrameId = 0;
        uint64_t surfaceGeneration = 0;
        uint64_t sceneGeneration = 0;
        uint64_t queryRevision = 0;
        float lastX = 0.0f;
        float lastY = 0.0f;
        bool inside = false;
        // VP3-C: the Object-ID readback is a synchronous GPU stall, so a
        // static hover point reuses the last hit until something that can
        // change the pixel identity (pointer, scene, surface or camera)
        // moves. The highlight pass still runs every frame from the cached
        // token, so the visible outline is never stale.
        uint32_t cachedObjectId = 0;
        uint32_t cachedEntityId = 0;
        uint64_t cachedQueryRevision = 0;
        uint64_t cachedSurfaceGeneration = 0;
        uint64_t cachedSceneGeneration = 0;
        uint32_t cachedCameraRevision = 0;
        uint32_t cachedActiveSlot = 0;
        /// v1.40: cache key is the concrete layout id (single/quad/columns/
        /// rows), not a single/quad bool, so switching between two-pane and
        /// quad geometry invalidates the reused Object-ID attachment.
        int32_t cachedLayout = -1;
        bool cacheValid = false;
        uint64_t readbackCount = 0;
        // Number of frames whose Object-ID attachment was re-rendered. A
        // static hover over an unchanged scene reuses the previous attachment
        // and must not increment this, mirroring the readback dirty gate.
        uint64_t pickPassCount = 0;
    };

    void RuntimeLoop() noexcept;
    void PerformEmergencyTeardown() noexcept;
    void RequestEmergencyStop() noexcept;
    bool WaitForRuntimeExit(std::chrono::milliseconds timeout);
    bool JoinRuntimeIfExited() noexcept;
    int32_t InitializeGraphics(RuntimeResult* result);
    bool TeardownGraphics() noexcept;
    int32_t InitializeRuntimeResources(RuntimeResult* result);
    bool TeardownRuntimeResources() noexcept;
    int32_t ConfigurePresentationSurface(int32_t backend, uint64_t hwnd,
                                         uint32_t width, uint32_t height,
                                         RuntimeResult* result);
    int32_t FetchPresentationSurfaceState(uint8_t* out, int32_t capacity,
                                          RuntimeResult* result);
    int32_t FetchPresentationSharedTexture(uint8_t* out, int32_t capacity,
                                           RuntimeResult* result);
    void PresentD3D12Frame() noexcept;
    void TeardownPresentationSurface() noexcept;
    void UpdateGlobalProofState() noexcept;
    void PublishSessionProofState() noexcept;
    bool EnsureRuntimeSession();
    void ApplyProjectEngineSettings();
    void PollProjectEngineSettings();
    void RefreshMeshRuntime();
    void SyncMeshRuntime();
    Engine::Scene* PresentationScene() const noexcept;
    void TeardownMeshRuntime();
    int32_t MakeRuntimeContextCurrent();
    int32_t SubmitOpenProject(const char* projectRoot,
                              const char* manifestPath,
                              const char* scenePath,
                              RuntimeResult* result);
    int32_t Submit(std::function<int32_t()> operation,
                   RuntimeResult* result,
                   int32_t stage);
    void FillRejectedResult(RuntimeResult* result,
                            int32_t status,
                            int32_t stage,
                            const char* diagnostic) const noexcept;
    void SetDiagnostic(const char* diagnostic) noexcept;
    void ForwardEvent(int32_t type,
                      uint64_t generation,
                      const char* payload);
    void ResetResult(RuntimeResult* result) const noexcept;
    void SetResult(RuntimeResult* result,
                   int32_t status,
                   int32_t stage,
                   int32_t errorCode,
                   const char* diagnostic,
                   int32_t stateAfter);
    int32_t RejectUnimplemented(int32_t stage, RuntimeResult* result);

    // ── A7 op-dispatch seam ────────────────────────────────
    static bool IsKnownOp(int32_t op) noexcept;
    static bool RequiresGraphicsContext(int32_t op) noexcept;
    static bool IsFetchOnlyOp(int32_t op) noexcept;
    static int32_t MinFetchCapacityForOp(int32_t op) noexcept;
    /// HRC-3 P2：只能经 `EngineHost_Fetch` 使用、不得经 `EngineHost_Dispatch` 的 op。

    /// HRC-3 P2：取整个 presentation 帧（Fetch-only）。必须在 runtime 线程执行
    /// （由 Fetch 的 Submit 保证），GL 读回在该线程内 make-current 后完成。
    /// frame_id 与像素在**同一次 Submit** 内取得，因此原子一致。
    /// HRC-3 D3：Fetch-only 的 typed pick 结果读取（绝不可经 Dispatch 到达）。
    int32_t FetchPickResult(uint8_t* outBuffer, int32_t capacity,
                            RuntimeResult* result);
    int32_t FetchRegionPickResult(uint8_t* outBuffer, int32_t capacity,
                                  RuntimeResult* result);
    int32_t FetchPresentationFrame(uint8_t* outBuffer, int32_t capacity,
                                   RuntimeResult* result);
    int32_t FetchGameViewFrame(uint8_t* outBuffer, int32_t capacity,
                               RuntimeResult* result);
    int32_t FetchRuntimeGameCamera(uint8_t* outBuffer, int32_t capacity,
                                   RuntimeResult* result);
    int32_t FetchTransportState(uint8_t* outBuffer, int32_t capacity,
                                RuntimeResult* result);
    bool RenderGameViewSurface();
    /// v1.29: resolves the presentation scene's enabled Camera component into
    /// an independent EditorCamera. Returns false when no usable camera exists.
    bool ResolveRuntimeGameCamera(Engine::Scene* scene,
                                  uint32_t width, uint32_t height,
                                  uint64_t sceneGeneration);
    void TeardownGameViewSurface() noexcept;
    int32_t FetchAsyncPresentationFrame(uint8_t* outBuffer, int32_t capacity,
                                        RuntimeResult* result,
                                        bool topLeft = false);
    int32_t FetchAsyncGameViewFrame(uint8_t* outBuffer, int32_t capacity,
                                    RuntimeResult* result,
                                    bool topLeft = false);
    /// Moves any queued copy whose fence has signalled into the "ready" state.
    // EC-M2.1: ring types are private; declared here so the fetch helpers can
    // name them before their definition lower in this header.
    struct AsyncReadbackSlot;
    struct AsyncReadbackPool;
    void PromoteAsyncReadbackSlots(AsyncReadbackPool& pool, bool& failed);
    /// Queues a copy into the next free slot of `pool`.
    /// Returns 0 when the copy was queued (or when every slot is still busy)
    /// and -1 when the GL objects could not be created.
    int32_t BeginAsyncReadback(AsyncReadbackPool& pool,
                               Engine::OpenGLFramebuffer& target,
                               uint64_t frameId);
    /// Consumes the oldest completed slot of `pool` into `outBuffer`.
    /// Returns the packet length, 0 for "pending" (nothing complete yet) or -1
    /// for a rejected readback. When nothing is queued yet but the target has
    /// advanced past `lastFetchedFrameId`, the copy is started here so a
    /// consumer that does not pump again still gets a frame. `topLeft` writes
    /// the rows already in Avalonia order instead of GL's bottom-up order.
    int32_t FetchAsyncPooledFrame(AsyncReadbackPool& pool,
                                  std::atomic<uint64_t>& lastFetchedFrameId,
                                  Engine::OpenGLFramebuffer* lazyTarget,
                                  uint64_t currentFrameId,
                                  uint8_t* outBuffer,
                                  int32_t capacity,
                                  RuntimeResult* result,
                                  bool topLeft = false);
    void CancelAsyncPresentationReadback(bool deleteObjects);
    void CancelAsyncGameViewReadback(bool deleteObjects);
    int32_t FetchViewportDepthRegion(const char* region,
                                     uint8_t* outBuffer, int32_t capacity,
                                     RuntimeResult* result);
    EditorSession* RequireSessionForEdit(RuntimeResult* result) noexcept;
    int32_t ExecuteSessionOp(int32_t op,
                             int32_t arg0,
                             int32_t arg1,
                             const char* strArg,
                             const char* strArg2,
                             const char* strArg3,
                             const float* floatArg,
                             RuntimeResult* result);
    int32_t ExecuteFetchOp(int32_t op,
                           int32_t arg0,
                           const char* strArg,
                           const char* strArg2,
                           const char* strArg3,
                           uint8_t* outBuffer,
                           int32_t capacity,
                           RuntimeResult* result);
    int32_t EnqueuePendingEdit(int32_t op,
    int32_t arg0,
    int32_t arg1,
    RuntimeResult* result);
    int32_t EnqueuePendingEdit(int32_t op,
                               int32_t arg0,
                               int32_t arg1,
                               float fx,
                               float fy,
                               RuntimeResult* result);
    int32_t EnqueuePendingEdit(int32_t op,
                               int32_t arg0,
                               int32_t arg1,
                               float fx,
                               float fy,
                               bool regionPick,
                               float rx0,
                               float ry0,
                               float rx1,
                               float ry1,
                               RuntimeResult* result,
                               int32_t maskKind = 0,
                               float circleX = 0.0f,
                               float circleY = 0.0f,
                               float circleRadius = 0.0f,
                               std::vector<float> polygon = {});
    int32_t EnqueueProjectionEdit(const std::string& projectionJson,
                                  RuntimeResult* result);
    /// HRC-3 D3���ύ pick ����capacity = 1������ outstanding��δȡ�ߣ�ʱ����
    /// `PICK_BUSY`����**�����ѡ����滻** outstanding request��
    int32_t EnqueuePickRequest(float x, float y, RuntimeResult* result);
    int32_t EnqueueRegionPickRequest(const float* rect, int32_t maskKind,
                                     const char* polygonText,
                                     RuntimeResult* result);
    bool RejectPickIfBusy(RuntimeResult* result);
    /// Slice E：登记 viewport 尺寸请求（只登记，不做任何 GL 调用）。
    /// 校验失败时写入结构化拒绝并返回 -1；成功返回 0 且 `status = SUCCESS`。
    int32_t EnqueueViewportResize(const float* widthHeight, RuntimeResult* result, bool forceRecreate = false);
    int32_t EnqueueCameraInput(const float* values, int32_t payloadVersion,
                               int32_t gizmoFlags,
                               const char* selectionSceneIdsText,
                               RuntimeResult* result);
    /// Slice E：在 `PumpOneFrame` 的 current-context 窗口内应用最新尺寸。
    ///
    /// 返回值：
    ///   - `0` = 无需应用，或应用成功（尺寸已切换，pending pick 已作废）；
    ///   - `1` = **fail-closed**：重建失败。本帧**不发布任何帧**（不推进 frame id），
    ///     host 保持存活，pick 一律 `NOT_READY`，请求被有界重试（故障排除后自愈）；
    ///   - `-1` = 致命（未使用；保留给未来的不可恢复错误）。
    // Transactional surface: 0 = committed/no-op, 1 = candidate failure (no frame), -1 = fatal.
    int32_t ApplyPendingViewportSize(RuntimeResult* result);
#if ENGINE_HOST_DEBUG_CONTROL
    void MaybeInjectDebugSurfaceRecreate();
#endif
    void PollRetiredPresentationSurfaces() noexcept;
    bool AcquireActiveSurfaceLease(uint64_t& surfaceGeneration,
                                   Engine::OpenGLFramebuffer*& surface) noexcept;
    void ReleaseActiveSurfaceLease() noexcept;
    void DrainRetiredPresentationSurfacesForShutdown() noexcept;
    bool CommitPresentationSurface(std::unique_ptr<Engine::OpenGLFramebuffer> candidate,
                                     const PendingViewportSize& request);
    /// HRC-3 D3：在 production render 之后对本帧请求做 readback，产出 typed 结果。
    void ServicePickRequestForFrame() noexcept;
    void ServiceRegionPickRequestForFrame(const PickFrameRequest& request) noexcept;
    bool AnyMeshUnderPickRay(float x, float y) const;
    bool AnyMeshInPickRegion(const PickFrameRequest& request) const;
    void UpdateSelectionHighlightTokens();
    /// HRC-3 D3：作废 pending / 已产出但未取走的 pick 结果。
    /// 任何 Stop / Close / terminal teardown 都必须调用；之后 Fetch 只返回
    /// `INVALID_STATE` + `STAGE_SHUTDOWN` 且**不产生 packet**。
    void InvalidatePickResult(const char* diagnostic) noexcept;
    /// HRC-3 D3：是否存在"已受理但尚未被取走"的 pick 结果（capacity=1 判定）。
    bool HasOutstandingPickResult() const noexcept;

    int32_t ExecutePendingEdit(PendingEdit& edit);
    void DrainPendingEdits() noexcept;
    void AbandonPendingEdits(const char* diagnostic) noexcept;
    void RecordEditFailure(const std::string& diagnostic);

    std::atomic<int32_t> m_State;
    std::atomic<uint64_t> m_Generation;
    uint64_t m_OperationId;
    std::atomic<int32_t> m_ViewportLayout{ENGINE_HOST_VIEWPORT_LAYOUT_SINGLE};
    std::atomic<int32_t> m_ActiveViewportSlot{1};
    std::atomic<float> m_ViewportSplitX{0.5f};
    std::atomic<float> m_ViewportSplitY{0.5f};
    std::atomic<uint64_t> m_FrameId;
    /// HRC-3 P2：最近一次**成功**交出 presentation frame 的 frame_id。
    /// 用于"没有新帧"的判定；0 表示尚未交出过一帧。
    std::atomic<uint64_t> m_LastFetchedFrameId{0};
    // EC-M2.1: bounded ring of PBO + GLsync slots so the GPU render, the DMA
    // copy into the PBO and the CPU fetch can overlap for consecutive frames.
    // The same infrastructure is shared by the presentation target and the
    // independent Game View surface (each pool owns its own PBOs and fences).
    struct AsyncReadbackSlot {
        unsigned int pbo = 0;
        int64_t pboBytes = 0;
        void* fence = nullptr;
        uint64_t frameId = 0;
        int32_t width = 0;
        int32_t height = 0;
        uint64_t startSequence = 0;
        /// The DMA copy for this slot is queued and has not completed yet.
        bool inFlight = false;
        /// The copy completed but the consumer has not taken it yet; it must
        /// never be overwritten before it is consumed or explicitly dropped.
        bool ready = false;
    };
    struct AsyncReadbackPool {
        static constexpr uint32_t kSlotCount = 3;
        AsyncReadbackSlot slots[kSlotCount];
        uint32_t nextSlot = 0;
        uint64_t sequence = 0;
        uint32_t inFlightCount = 0;
        uint64_t lastStartedFrameId = 0;
    };
    /// True while any slot still owns a queued or unconsumed copy.
    static bool PoolHasWork(const AsyncReadbackPool& pool) noexcept {
        for (uint32_t i = 0; i < AsyncReadbackPool::kSlotCount; ++i) {
            if (pool.slots[i].inFlight || pool.slots[i].ready) return true;
        }
        return false;
    }
    AsyncReadbackPool m_AsyncReadback;
    AsyncReadbackPool m_GameViewAsyncReadback;
    /// Set once a consumer asks for the async path; the render side only queues
    /// PBO copies while a consumer actually uses async fetch.
    bool m_AsyncPresentationUsed = false;
    bool m_GameViewAsyncUsed = false;
    /// Drops every slot of `pool` (fences always, PBOs only when asked) so a
    /// resize / teardown cannot hand a stale copy to the next consumer.
    void ResetAsyncReadbackPool(AsyncReadbackPool& pool, bool deleteObjects);
    mutable std::string m_LastDiagnostic;
    RuntimeResult m_LastFrameResult;
    RuntimeResult m_BootstrapResult{};
    EngineHostEventCallback m_EventCallback;
    void* m_EventUserData;
    std::thread::id m_CreationThreadId;
    std::unique_ptr<Engine::OpenGLGraphicsFactory> m_GraphicsFactory;

    // v1.30 additive D3D12 presentation sink (parallel to the GL readback path).
    std::unique_ptr<EngineHostBridge::PresentationSurfaceD3D12> m_PresentationSurface;
    uint64_t m_PresentHwnd{0};
    uint32_t m_PresentWidth{0};
    uint32_t m_PresentHeight{0};
    uint32_t m_PresentSurfaceGeneration{0};
    uint32_t m_PresentStatus{0};   // 0 ok, 1 unsupported, 2 device lost
    std::atomic<uint64_t> m_PresentCount{0};
    std::unique_ptr<Engine::Application> m_Application;
    std::unique_ptr<Engine::OpenGLContext> m_RenderContext;
    std::unique_ptr<Engine::OpenGLFramebuffer> m_OffscreenFbo;
    /// HRC-3 P1：production presentation target（与上面的 64×64 探针 FBO 相互独立）。
    std::unique_ptr<Engine::OpenGLFramebuffer> m_PresentationFbo;
    // v1.41: lazily created D3D11/WGL shared-texture producer. It stays null
    // until a consumer actually asks for op 92, so hosts that never use GPU
    // interop allocate nothing and keep the PBO readback path untouched.
    std::unique_ptr<EngineHostBridge::SharedTextureProducerD3D11>
        m_SharedTextureProducer;
    uint32_t m_SharedTextureGenerationBase = 0;
    bool m_SharedTextureProbeAttempted = false;
    // EC-ALIGN v1.28: independent Game View / PiP surface. It never shares the
    // editor selection/highlight/pick output.
    std::unique_ptr<Engine::OpenGLFramebuffer> m_GameViewFbo;
    uint32_t m_GameViewWidth = 480;
    uint32_t m_GameViewHeight = 270;
    std::atomic<bool> m_GameViewEnabled{false};
    std::atomic<uint64_t> m_GameViewFrameId{0};
    std::atomic<uint64_t> m_GameViewLastFetchedFrameId{0};

    // v1.29: runtime Game Camera binding, resolved from the presentation
    // scene's enabled Camera component. Owned by EngineHost so the editor
    // production camera is never mutated by the Game View surface.
    struct GameCameraBinding {
        std::unique_ptr<Engine::EditorCamera> camera;
        uint64_t sceneEntityId = 0;
        uint64_t sceneGeneration = 0;
        bool hasRuntimeCamera = false;
        bool isFallback = true;
    };
    GameCameraBinding m_GameCamera;

    // v1.29: native-authoritative transport counters.
    std::atomic<uint32_t> m_PlayCount{0};
    std::atomic<uint32_t> m_StopCount{0};
    std::atomic<uint32_t> m_PauseCount{0};
    std::atomic<uint32_t> m_StepCount{0};
    std::atomic<uint32_t> m_TransportGeneration{0};
    struct RetiredPresentationSurface {
        std::unique_ptr<Engine::OpenGLFramebuffer> fbo;
        uint64_t surfaceGeneration = 0;
        void* fence = nullptr;
        uint32_t cpuReferences = 0;
        uint32_t gpuReferences = 1;
        uint32_t readbackReferences = 0;
        uint32_t renderGraphReferences = 0;
        bool fenceSignaled = false;
        bool fenceQueryFailed = false;
        RetiredPresentationSurface() = default;
        RetiredPresentationSurface(RetiredPresentationSurface&&) noexcept = default;
        RetiredPresentationSurface& operator=(RetiredPresentationSurface&&) noexcept = default;
    };
    std::vector<RetiredPresentationSurface> m_RetiredPresentationSurfaces;
    std::atomic<uint32_t> m_ReleasedPresentationSurfaceCount{0};
    std::atomic<bool> m_LastPickCpuCandidate{false};
    std::atomic<uint32_t> m_ActiveSurfaceLeaseCount{0};
    std::atomic<uint64_t> m_PickLeaseAcquireCount{0};
    std::atomic<uint64_t> m_PickLeaseReleaseCount{0};
#if ENGINE_HOST_DEBUG_CONTROL
    bool m_DebugRecreateOnceConsumed = false;
    bool m_DebugFailCandidateOnceConsumed = false;
#endif
    /// 呈现目标的尺寸策略。bootstrap 时以编译期常量初始化，之后由宿主上报的
    /// 视口尺寸驱动。放在这里而不是每次重算，是因为"要不要重建"的判断必须跨帧
    /// 保持状态（去重、零尺寸期间保留上一有效值），否则每次 PumpOneFrame 都会
    /// 重建一次 FBO。
    editor_bridge::PresentationTargetPolicy m_PresentationSizePolicy;
    /// 在 current-context 窗口内把策略的决策落到 FBO 上。返回 true 表示本帧
    /// 发生了重建（调用方据此知道后续的 viewport/scissor 需要重新设置）。
    bool ApplyPresentationTargetSize();
    std::atomic<uint32_t> m_LastProductionRenderableCount{0};
    // UI-EC EC-05 (ABI v1.26): per-frame draw calls observed on the runtime
    // thread. The frame baseline is captured before the render sequence so the
    // reported number is the delta this frame actually submitted, not an
    // ever-growing total.
    uint32_t m_FrameDrawCallBaseline = 0;
    std::atomic<uint32_t> m_LastFrameDrawCalls{0};
    // v1.43: same baseline-delta pattern for the submitted triangle/vertex
    // counters. Only indexed TriangleList draws contribute, matching the
    // in-engine performance window.
    uint32_t m_FrameVertexBaseline = 0;
    uint32_t m_FrameTriangleBaseline = 0;
    std::atomic<uint32_t> m_LastFrameVertices{0};
    std::atomic<uint32_t> m_LastFrameTriangles{0};
    // EC-ALIGN: exact revision/generation of the last published frame.
    uint64_t m_FrameDocumentRevision = 0;
    uint64_t m_FrameProjectionGeneration = 0;
    uint64_t m_FrameSceneGeneration = 0;
    uint64_t m_FrameSurfaceGeneration = 0;
    uint32_t m_FrameEntityCount = 0;

    // P4-B C4: production camera external input (managed -> native)
    Engine::EditorCameraInput m_ProductionCameraInput{};
    bool m_ProductionCameraInputPending = false;
    /// Op-31 arg1 extension: bit0 local gizmo axes, bits1..2 tool (0..3),
    /// bit3 extension marker, bit4 View orientation, bit5 primary pivot,
    /// bit6 3D-cursor pivot.
    // Matches Application's own default: valid bit + Move tool. Frames pumped
    // without an op-31 gizmo update (native tests, headless seams) must keep the
    // move gizmo instead of being forced into the Select tool by a zero push.
    int32_t m_ProductionGizmoFlags = 0x8 | (1 << 1);
    /// Optional 3D-cursor pivot sent in the op-31 strArg `;c=x,y,z` suffix.
    Engine::Vec3 m_ProductionCursorPosition{};
    /// Optional explicit Gimbal basis sent in the op-31 strArg `;g=` suffix.
    Engine::Vec3 m_ProductionGizmoBasis[3]{};
    bool m_ProductionGizmoBasisValid = false;
    /// v1.65 op 128: presentation-only custom extension gizmo shape.
    Engine::Editor::ScreenGizmoCustomGizmo m_ProductionCustomGizmo;
    ViewportHoverState m_HoverState;
    std::vector<uint64_t> m_SelectionSceneIds;
    std::vector<uint32_t> m_SelectionObjectIds;
    mutable std::mutex m_CameraStateMutex;
    mutable EditorCameraState m_LastCameraState{};
    EditorCameraState m_PendingCameraState{};
    bool m_CameraStatePending = false;
    /// v1.33: slot 0 is unused; slots 1..4 mirror viewport ids 1..4. Slot 1 is
    /// backed by the live camera and never read from this array.
    EditorCameraState m_ViewportCameraSlots[ENGINE_HOST_VIEWPORT_SLOT_COUNT]{};
    bool m_ViewportCameraSlotSet[ENGINE_HOST_VIEWPORT_SLOT_COUNT]{};
    /// v1.34: slot camera objects for panes 2..4. Slot 1 stays the application's
    /// live editor camera so existing single-view behavior is identity-preserving.
    /// `m_SlotCameraDirty` means the stored snapshot must be applied before the
    /// next render; it is cleared once applied and never set by live navigation,
    /// so orbiting a pane is not overwritten by its own snapshot.
    std::unique_ptr<Engine::EditorCamera>
        m_ViewportSlotCameras[ENGINE_HOST_VIEWPORT_SLOT_COUNT];
    bool m_ViewportSlotCameraDirty[ENGINE_HOST_VIEWPORT_SLOT_COUNT]{};
    void ApplyPendingEditorCameraState();
    void RefreshEditorCameraSnapshot();
    /// Creates/updates a slot camera and applies its stored snapshot when dirty.
    /// Returns nullptr for slot 1 (the application live camera).
    Engine::EditorCamera* ResolveSlotCamera(int32_t slot);
    /// Writes back the live slot camera state so GetViewportCameraState is not
    /// stale after input-driven navigation.
    void RefreshSlotCameraStates();
    /// 2x2 pane rectangle in canonical top-left pixels. Single layout maps every
    /// slot to the full frame. Quad uses the persisted split ratios; both panes
    /// share the rounded split pixel so no pixel is owned twice.
    void PaneRect(int32_t slot, int32_t layout, int32_t width,
                  int32_t height, int32_t* x, int32_t* y,
                  int32_t* outWidth, int32_t* outHeight) const;
    int32_t PaneAtPoint(float x, float y, int32_t width, int32_t height) const;
    /// v1.34: builds the CPU pick ray for a framebuffer point. In quad layout
    /// the ray uses the camera and NDC box of the pane under the point, so
    /// detail/snap queries agree with the per-pane Object-ID pass.
    bool BuildViewportPickRay(float x, float y, Engine::Vec3* origin,
                              Engine::Vec3* direction) const;
    // UI-EC EC-05 (ABI v1.26): presentation state is value-only. Dispatch records
    // the request; the runtime thread applies it at frame start, where the GL
    // context and the production camera actually exist. "unset" sentinels keep
    // the native defaults until the managed UI writes once.
    static constexpr int32_t kViewModeUnset = -1;
    static constexpr float kFlySpeedUnset = -1.0f;
    int32_t m_RequestedViewMode = kViewModeUnset;
    float m_RequestedFlySpeed = kFlySpeedUnset;
    int32_t m_AppliedViewMode = kViewModeUnset;
    float m_AppliedFlySpeed = kFlySpeedUnset;
    void ApplyPendingPresentationState();
    ViewportRuntimeCoordinator m_ViewportRuntime;
    uint64_t m_PendingCameraRequestSequence = 0;
    std::unique_ptr<EditorSession> m_Session;
    std::atomic<uint64_t> m_LastDuplicatedEntityId{0};
    std::atomic<uint64_t> m_LastInstantiatedEntityId{0};
    std::unique_ptr<Engine::Content::MeshAssetResolver> m_MeshResolver;
    std::unique_ptr<Engine::MeshRuntimeScene> m_MeshRuntimeScene;
    // v1.52: last editor-script execution result (JSON) for op 108.
    std::string m_EditorScriptResultJson;
    // v1.54: ephemeral per-entity local TRS overrides (pos3, eulerDeg3,
    // scale3) pushed during gizmo drags; re-applied to the edit scene
    // before every presented frame until cleared (ops 111/112).
    std::unordered_map<uint64_t, std::array<float, 9>> m_TransformOverrides;
    void ApplyTransformOverrides(Engine::Scene* scene);
    // v1.56: edit-mode animation scrub lock (ops 114/115).
    bool m_AnimationScrubEnabled = false;
    float m_AnimationScrubTime = 0.0f;
    void ApplyAnimationScrub(Engine::Scene* scene);
    float MaxEditSceneAnimationDuration(Engine::Scene* scene);
    // v1.58: edit-mode animation transport (ops 117/118). The host owns
    // the advancing clock (the edit scene is not ticked); Advance* adds
    // dt*speed to the scrub time each presented frame.
    bool m_AnimationTransportPlaying = false;
    bool m_AnimationTransportLoop = false;
    float m_AnimationTransportSpeed = 1.0f;
    void AdvanceAnimationTransport(Engine::Scene* scene, float dtSeconds);
    std::unique_ptr<Engine::TextureGpuCache> m_TextureGpuCache;

    mutable std::mutex m_Mutex;
    mutable std::recursive_mutex m_CallbackMutex;
    mutable std::mutex m_SessionProofMutex;
    std::mutex m_LifecycleMutex;
    std::mutex m_JoinMutex;
    std::condition_variable m_CommandCondition;
    std::condition_variable m_LifecycleCondition;
    std::deque<std::shared_ptr<Command>> m_Commands;
    std::deque<PendingEdit> m_PendingEdits;
    std::map<int64_t, PendingEdit> m_CompletedEdits;
    int64_t m_NextEditId{1};

    // ── HRC-3 D3：pick 状态（capacity = 1）──
    //
    // m_PickResultPresent / m_PickResultFetched 共同表达"outstanding"：
    // 产出后未被 Fetch 取走即为 outstanding，此时新请求必须 PICK_BUSY。
    // m_PickResultInvalidated 表达"曾有 pending/request，但被 teardown 作废"，
    // 此时 Fetch 返回 INVALID_STATE + STAGE_SHUTDOWN 且**不产生 packet**。
    PickFrameRequest m_PickFrameRequest;
    /// Slice E：待应用的 viewport 尺寸（capacity=1，last-wins）。
    /// 由 `Dispatch(SET_VIEWPORT_SIZE)` 写、`PumpOneFrame` 消费；受 `m_Mutex` 保护。
    PendingViewportSize m_PendingViewportSize;
    /// Slice E：本帧已应用 resize ⇒ DrainPendingEdits 中登记的 pick 必须作废
    /// （其坐标属于旧尺寸空间）。在 `PumpOneFrame` 的 ServicePickRequestForFrame
    /// 之后清除。
    bool m_InvalidatePickForThisFrame = false;
    /// Slice E：重建失败后的**有界重试**计数（受 `m_Mutex` 保护）。
    /// 失败时请求被重新登记；连续失败超过上限后停止重试（保持 fail-closed）。
    int32_t m_ViewportResizeRetries = 0;
    // True while a usable active or retained presentation FBO exists.
    // Candidate failure keeps the old FBO and therefore does not clear it.
    std::atomic<bool> m_PresentationTargetValid{true};
    PickResultPacket m_PickResult{};
    bool m_PickResultPresent = false;
    bool m_PickResultFetched = false;
    bool m_PickResultInvalidated = false;
    RegionPickResultState m_RegionPickResult;
    bool m_RegionPickInvalidated = false;
    std::vector<int32_t> m_RegionPickScratch;

    // ── D3-H8-1：outstanding request（capacity = 1 的真正判据）──
    //
    // 此前只跟踪 `m_PickFrameRequest.active`（已 dispatch）与
    // `m_PickResultPresent`（已产出），**漏掉「已受理、仍在 pending 队列、
    // 尚未 dispatch」这一态**，导致 A 还在队列里时 B 被错误受理。
    // 现在以 request id 作为唯一 outstanding 标志，覆盖三态：
    //   Idle                          → 0
    //   Queued(A) / Dispatched(A) / Produced-not-yet-fetched(A) → A 的 id
    // Fetch 消费或 teardown 作废时清零。
    uint64_t m_PickOutstandingRequestId = 0;

    // D3-H8-3：outstanding request 绑定受理时的 runtime generation；
    // 旧 generation 的 request 永远不能在新一代里重新出现。
    uint64_t m_PickOutstandingGeneration = 0;
    std::atomic<int32_t> m_PendingEditAccepted{0};
    std::atomic<int32_t> m_PendingEditExecuted{0};
    std::atomic<int32_t> m_PendingEditFailed{0};
    std::atomic<int32_t> m_PendingEditLastContextCurrent{0};
    std::atomic<uint64_t> m_PendingEditLastFrameId{0};
    std::jthread m_RuntimeThread;
    std::thread::id m_OwnerThreadId;
    std::atomic<bool> m_AcceptingCommands;
    std::atomic<bool> m_StopRequested;
    std::atomic<bool> m_EmergencyTeardownRequested;
    std::atomic<bool> m_EmergencyTeardownCompleted;
    std::atomic<bool> m_GraphicsTeardownAttempted;
    std::atomic<bool> m_GraphicsTeardownSucceeded;
    std::atomic<bool> m_LifecycleTimedOut;
    std::atomic<bool> m_ShutdownComplete;
    std::atomic<uint64_t> m_LastMakeCurrentCount{0};
    std::atomic<uint64_t> m_LastUncurrentCount{0};
    std::atomic<uint64_t> m_TickCount{0};
    std::string m_ProjectSettingsPath;
    std::filesystem::file_time_type m_ProjectSettingsLastWrite{};
    uint64_t m_ProjectSettingsPollCounter = 0;
    std::atomic<uint32_t> m_FboId{0};
    std::atomic<uint32_t> m_FboWidth{0};
    std::atomic<uint32_t> m_FboHeight{0};
    std::atomic<bool> m_ApplicationReady{false};
    std::atomic<bool> m_FboReady{false};
    std::atomic<bool> m_SessionAttached{false};
    std::atomic<bool> m_ReadbackVerified{false};
    std::atomic<uint32_t> m_SessionStopCount{0};
    std::atomic<uint32_t> m_SessionOnCreateCount{0};
    std::atomic<uint32_t> m_SessionOnDestroyCount{0};
    std::atomic<uint32_t> m_SessionGameplayHandleCount{0};
    std::atomic<int32_t> m_SessionPlaying{0};
    std::atomic<int32_t> m_SessionRuntimeScenePresent{0};
    std::atomic<int32_t> m_SessionScriptValid{0};
    std::atomic<int32_t> m_SessionCallbackAttached{0};
    std::atomic<int32_t> m_SessionGameplayScenePresent{0};
    std::atomic<int32_t> m_SessionHudDirty{0};
    std::atomic<int32_t> m_SessionAllocatorPresent{0};
    std::atomic<int32_t> m_SessionProofPresent{0};
    std::atomic<bool> m_GlobalApplicationPresent{false};
    std::atomic<bool> m_GlobalTimeInitialized{false};
    std::atomic<bool> m_GlobalSceneInitialized{false};
    std::atomic<bool> m_GlobalJobSystemPresent{false};
    std::atomic<bool> m_GlobalResourceManagerPresent{false};
    std::atomic<bool> m_GlobalFileWatcherPresent{false};
    bool m_ThreadStarted;
    bool m_ThreadExited;
};

}

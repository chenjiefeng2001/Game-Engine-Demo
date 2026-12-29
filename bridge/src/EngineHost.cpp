#include "EngineHost.h"
#include <nlohmann/json.hpp>
#include "EditorScriptHost.h"
#include "PresentationSurfaceD3D12.h"
#include "SharedTextureProducerD3D11.h"
#include "ViewportSelectionMask.h"
#include <array>
#include "Engine/Application.h"
#include "Engine/Animation/SkinningComponent.h"
#include "Engine/OpenGL/OpenGLContext.h"
#include "Engine/OpenGL/OpenGLFramebuffer.h"
#include "Engine/OpenGL/OpenGLGraphicsFactory.h"
#include "Engine/Core/JobSystem.h"
#include "Engine/Core/EngineSettings.h"
#include "Engine/Core/Log.h"
#include "Engine/Core/LogRing.h"
#include "Engine/Core/Resources/FileWatcher.h"
#include "Engine/Core/Resources/ResourceManager.h"
#include "Engine/Core/Scene/SceneManager.h"
#include "Engine/Core/RHI/RenderQueue.h"
#include "Engine/Core/RenderResources/Texture.h"
#include "Engine/Core/RHI/RenderCommand.h"
#include "Engine/Core/Content/MeshAssetResolver.h"
#include "Engine/Core/RHI/MeshRuntimeScene.h"
#include "Engine/Core/RHI/MeshGpuResource.h"
#include "Engine/Core/RHI/MeshRenderer.h"
#include "Engine/Core/RHI/TextureGpuResource.h"
#include "AssetImport/MaterialRuntimeBinding.h"
#include "AssetImport/MeshAssetReader.h"
#include "AssetImport/MeshAssetWriter.h"
#include "Engine/Core/Renderer/SpriteBatch.h"
#include "Engine/Platform/PlatformUtils.h"
#include "Engine/Scripting/GameplayAPI.h"
#include "Engine/Scripting/ScriptAPI.h"
#include "EditorSession.h"
#include "Engine/Core/GameObject/CameraComponent.h"
#include "Engine/Core/GameObject/LightProbeComponent.h"


#include <charconv>
#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <limits>
#include <string_view>
#include <stdexcept>
#include <utility>

namespace editor_bridge {
namespace ViewportSelectionMask = EngineHostBridge::ViewportSelectionMask;
namespace {
#if ENGINE_HOST_DEBUG_CONTROL
constexpr const char* kDebugRecreateOnce = "EDITOR_BRIDGE_DEBUG_RECREATE_ONCE";
constexpr const char* kDebugFailCandidateOnce = "EDITOR_BRIDGE_DEBUG_FAIL_CANDIDATE_ONCE";
constexpr uint64_t kDebugFailCandidateMinFrames = 30;
constexpr uint64_t kDebugRecreateMinFrames = 300;

static bool DebugControlFlag(const char* name) {
    const char* value = std::getenv(name);
    return value && value[0] != '\0' && std::strcmp(value, "0") != 0;
}

static bool SurfaceDebugLoggingEnabled() {
    return DebugControlFlag(kDebugRecreateOnce) ||
           DebugControlFlag(kDebugFailCandidateOnce);
}

#define ENGINE_HOST_SURFACE_DEBUG_LOG(...) \
    do { if (SurfaceDebugLoggingEnabled()) ENGINE_LOG_INFO("EditorBridge", __VA_ARGS__); } while (0)
#else
#define ENGINE_HOST_SURFACE_DEBUG_LOG(...) ((void)0)
#endif


// Shared quad-split rounding; defined with PaneRect below so the render pass,
// hit testing and CPU pick rays cannot drift apart.
int32_t PaneSplit(int32_t extent, float ratio);
/// Pane count for a layout: 1 single, 2 columns/rows, 4 quad. Defined with
/// PaneRect below; used by the render pass and the layout export validation.
int32_t PaneSlotCount(int32_t layout);

// A7-1 起冻结的 EngineHost ABI 版本，单一来源见 capi.h。
// HRC-2-A Readiness 之前不得再新增导出；新增必须同时给出 gate 归属与 negative evidence。
constexpr uint32_t kEngineHostAbiVersion = ENGINE_HOST_ABI_VERSION;

// v1.4 / P-1：pick packet 的布局是**冻结**的（只是把 reserved 正名为 entity_index）。
// 把它写成编译期断言：任何字段重排/增删都会在构建期失败，而不是让 managed
// 解码器在运行期读到错位数据。
static_assert(sizeof(PickResultPacket) == 32,
              "PickResultPacket must stay 32 bytes");
static_assert(offsetof(PickResultPacket, struct_size) == 0, "layout");
static_assert(offsetof(PickResultPacket, status) == 4, "layout");
static_assert(offsetof(PickResultPacket, frame_id) == 8, "layout");
static_assert(offsetof(PickResultPacket, request_id) == 16, "layout");
static_assert(offsetof(PickResultPacket, entity_id) == 24, "layout");
static_assert(offsetof(PickResultPacket, entity_index) == 28, "layout");
constexpr float kMaxEffectiveDtSeconds = 0.1f;
constexpr auto kRuntimeStartupTimeout = std::chrono::seconds(5);
constexpr auto kRuntimeShutdownTimeout = std::chrono::seconds(5);

// Slice E：viewport 重建失败后的**有界重试**上限。
// 失败时请求被重新登记并每帧重试一次；超过上限后停止重试（保持 fail-closed：
// 不发布帧、不 pick），等待新的 SET_VIEWPORT_SIZE 请求或 project 重开。
constexpr int32_t kMaxViewportResizeRetries = 8;

// The outline selection set is uploaded as a sorted SSBO, so the old 64-id
// uniform-array limit no longer applies. Retain a generous sanity bound so a
// malformed payload cannot allocate unbounded memory.
constexpr int32_t kMaxSelectionSceneIds = 65536;

bool ParseU64(const char* text, uint64_t* out) {
    if (!text || !*text || !out) return false;
    try {
        size_t used = 0;
        const unsigned long long value = std::stoull(text, &used, 10);
        if (used != std::strlen(text)) return false;
        *out = static_cast<uint64_t>(value);
        return true;
    } catch (...) {
        return false;
    }
}

Engine::GameObject* FindSceneObjectById(Engine::Scene& scene,
                                        uint64_t entityId) {
    for (auto* object : scene.GetAllEntities()) {
        if (object && object->GetSceneEntityId() == entityId)
            return object;
    }
    return nullptr;
}

bool ParseI32(const char* text, int32_t* out) {
    if (!text || !*text || !out) return false;
    try {
        size_t used = 0;
        const long value = std::stol(text, &used, 10);
        if (used != std::strlen(text)) return false;
        *out = static_cast<int32_t>(value);
        return true;
    } catch (...) {
        return false;
    }
}

bool ParseRevertRequest(const char* text, uint64_t* root, uint64_t* local,
                        std::string* component, std::string* field) {
    if (!text || !root || !local || !component || !field) return false;
    std::string value(text);
    const size_t a = value.find(';');
    if (a == std::string::npos) return false;
    const std::string rootText = value.substr(0, a);
    const std::string rest = value.substr(a + 1);
    if (!ParseU64(rootText.c_str(), root) || *root == 0) return false;
    if (rest == "*") {
        *local = 0;
        *component = "*";
        *field = "*";
        return true;
    }
    const size_t b = rest.find(';');
    if (b == std::string::npos) return false;
    const size_t c = rest.find(';', b + 1);
    if (c == std::string::npos) return false;
    if (rest.find(';', c + 1) != std::string::npos) return false;
    if (!ParseU64(rest.substr(0, b).c_str(), local) || *local == 0)
        return false;
    *component = rest.substr(b + 1, c - b - 1);
    *field = rest.substr(c + 1);
    return !component->empty() && !field->empty();
}
bool ParseParentRequest(const char* text, uint64_t* child, uint64_t* parent,
                        int32_t* mode) {
    if (!text || !child || !parent || !mode) return false;
    std::string value(text);
    const size_t a = value.find(';');
    if (a == std::string::npos) return false;
    const size_t b = value.find(';', a + 1);
    if (b == std::string::npos) return false;
    if (value.find(';', b + 1) != std::string::npos) return false;
    if (!ParseU64(value.substr(0, a).c_str(), child)) return false;
    if (!ParseU64(value.substr(a + 1, b - a - 1).c_str(), parent)) return false;
    try {
        *mode = std::stoi(value.substr(b + 1));
    } catch (...) {
        return false;
    }
    return *mode == 0 || *mode == 1;
}

bool TestFailure(const char* name) {
    const char* value = std::getenv(name);
    return value && std::strcmp(value, "1") == 0;
}

int32_t StatusForStage(int32_t stage) noexcept {
    switch (stage) {
    case ENGINE_HOST_STAGE_TICK:
        return ENGINE_HOST_STATUS_TICK_FAULT;
    case ENGINE_HOST_STAGE_SHUTDOWN:
        return ENGINE_HOST_STATUS_SHUTDOWN_FAILED;
    case ENGINE_HOST_STAGE_OPEN_PROJECT:
    case ENGINE_HOST_STAGE_PLAY:
    case ENGINE_HOST_STAGE_SESSION:
    case ENGINE_HOST_STAGE_EDIT:
        return ENGINE_HOST_STATUS_SESSION_FAILED;
    case ENGINE_HOST_STAGE_GL_CONTEXT:
    case ENGINE_HOST_STAGE_GLAD:
    case ENGINE_HOST_STAGE_FBO:
        return ENGINE_HOST_STATUS_GL_FAILED;
    default:
        return ENGINE_HOST_STATUS_INIT_FAILED;
    }
}

bool IsValidEditorCameraState(const EditorCameraState& state) noexcept {
    if (state.struct_size != sizeof(EditorCameraState)) return false;
    if (state.projection < 0 || state.projection > 1) return false;
    return std::isfinite(state.position_x) && std::isfinite(state.position_y) &&
        std::isfinite(state.position_z) && std::isfinite(state.focus_x) &&
        std::isfinite(state.focus_y) && std::isfinite(state.focus_z) &&
        std::isfinite(state.yaw) && std::isfinite(state.pitch) &&
        std::isfinite(state.distance) && state.distance > 0 &&
        std::isfinite(state.field_of_view) && state.field_of_view > 0 &&
        std::isfinite(state.orthographic_size) && state.orthographic_size > 0 &&
        std::isfinite(state.near_plane) && state.near_plane > 0 &&
        std::isfinite(state.far_plane) && state.far_plane > state.near_plane &&
        std::isfinite(state.roll);
}

}

EngineHost::EngineHost()
    : m_State(ENGINE_HOST_STATE_CREATED),
      m_Generation(0),
      m_OperationId(0),
      m_FrameId(0),
      m_LastDiagnostic(),
      m_LastFrameResult{},
      m_EventCallback(nullptr),
      m_EventUserData(nullptr),
      m_CreationThreadId(std::this_thread::get_id()),
      m_AcceptingCommands(false),
      m_StopRequested(false),
      m_EmergencyTeardownRequested(false),
      m_EmergencyTeardownCompleted(false),
      m_GraphicsTeardownAttempted(false),
      m_GraphicsTeardownSucceeded(false),
      m_LifecycleTimedOut(false),
      m_ShutdownComplete(false),
      m_ThreadStarted(false),
      m_ThreadExited(false) {
    ResetResult(&m_LastFrameResult);
    m_LastFrameResult.status = ENGINE_HOST_STATUS_SUCCESS;
    m_LastFrameResult.stage = ENGINE_HOST_STAGE_BOOTSTRAP;
}

void EngineHost::RequestEmergencyStop() noexcept {
    m_AcceptingCommands = false;
    m_State = ENGINE_HOST_STATE_FAULTED;
    m_EmergencyTeardownRequested = true;
    m_StopRequested = true;
    m_CommandCondition.notify_all();
}

bool EngineHost::WaitForRuntimeExit(std::chrono::milliseconds timeout) {
    if (!m_RuntimeThread.joinable()) return true;
    std::unique_lock<std::mutex> lock(m_Mutex);
    return m_LifecycleCondition.wait_for(lock, timeout, [this]() {
        return m_ThreadExited;
    });
}

bool EngineHost::JoinRuntimeIfExited() noexcept {
    if (!m_RuntimeThread.joinable()) return true;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_ThreadExited) return false;
    }
    std::lock_guard<std::mutex> joinLock(m_JoinMutex);
    if (m_RuntimeThread.joinable() &&
        m_RuntimeThread.get_id() != std::this_thread::get_id()) {
        m_RuntimeThread.join();
    }
    return true;
}

EngineHost::~EngineHost() noexcept {
    m_ViewportRuntime.BeginClosing();
    try {
        Shutdown(nullptr);
    } catch (...) {
    }

    if (m_RuntimeThread.joinable()) {
        RequestEmergencyStop();
        if (!WaitForRuntimeExit(kRuntimeShutdownTimeout) ||
            !JoinRuntimeIfExited()) {
            std::fprintf(stderr, "EngineHost runtime did not exit before destroy deadline\n");
            std::terminate();
        }
    }
    m_ViewportRuntime.MarkDestroyed();
}

int32_t EngineHost::RecordFailure(RuntimeResult* result,
                                   int32_t status,
                                   int32_t stage,
                                   const char* diagnostic) {
    FillRejectedResult(result, status, stage, diagnostic);
    return -1;
}

void EngineHost::SetDiagnostic(const char* diagnostic) noexcept {
    std::lock_guard<std::mutex> lock(m_Mutex);
    try {
        if (diagnostic) {
            m_LastDiagnostic = diagnostic;
        } else {
            m_LastDiagnostic.clear();
        }
    } catch (...) {
    }
}

void EngineHost::ResetResult(RuntimeResult* result) const noexcept {
    if (!result) return;
    std::thread::id ownerThreadId;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        ownerThreadId = m_OwnerThreadId;
    }
    std::memset(result, 0, sizeof(*result));
    result->struct_size = static_cast<uint32_t>(sizeof(RuntimeResult));
    result->abi_version = kEngineHostAbiVersion;
    result->state_before = m_State.load();
    result->state_after = m_State.load();
    result->generation = m_Generation.load();
    result->owner_thread_id = std::hash<std::thread::id>{}(ownerThreadId);
}

void EngineHost::FillRejectedResult(RuntimeResult* result,
                                     int32_t status,
                                     int32_t stage,
                                     const char* diagnostic) const noexcept {
    if (!result) return;
    ResetResult(result);
    result->status = status;
    result->stage = stage;
    result->error_code = 0;
    result->diagnostic_length = diagnostic
        ? static_cast<uint32_t>(std::strlen(diagnostic))
        : 0u;
    const_cast<EngineHost*>(this)->SetDiagnostic(diagnostic);
}

void EngineHost::SetResult(RuntimeResult* result,
                            int32_t status,
                            int32_t stage,
                            int32_t errorCode,
                            const char* diagnostic,
                            int32_t stateAfter) {
    if (!result) return;
    const int32_t stateBefore = m_State.load();
    ResetResult(result);
    result->status = status;
    result->stage = stage;
    result->operation_id = ++m_OperationId;
    result->frame_id = m_FrameId;
    result->state_before = stateBefore;
    result->state_after = stateAfter;
    result->error_code = errorCode;
    if (diagnostic) {
        const size_t length = std::strlen(diagnostic);
        result->diagnostic_length = length > std::numeric_limits<uint32_t>::max()
                                        ? std::numeric_limits<uint32_t>::max()
                                        : static_cast<uint32_t>(length);
        result->diagnostic_truncated = length > std::numeric_limits<uint32_t>::max()
                                           ? 1u
                                           : 0u;
    }
    SetDiagnostic(diagnostic);
}

bool EngineHost::IsOwnerThread() const {
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_ThreadStarted && !m_ThreadExited &&
           m_OwnerThreadId == std::this_thread::get_id();
}

bool EngineHost::IsCreationThread() const {
    return m_CreationThreadId == std::this_thread::get_id();
}

int32_t EngineHost::Submit(std::function<int32_t()> operation,
                           RuntimeResult* result,
                           int32_t stage) {
    if (!operation) {
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_INVALID_STATE,
                           stage,
                           "operation is empty");
        return -1;
    }

    if (IsOwnerThread()) {
        try {
            const int32_t code = operation();
            PublishSessionProofState();
            return code;
        } catch (...) {
            PublishSessionProofState();
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_INIT_FAILED,
                               stage,
                               "owner-thread operation failed");
            return -1;
        }
    }

    auto command = std::make_shared<Command>();
    command->operation = std::move(operation);
    command->result = result;
    command->stage = stage;
    auto completion = command->completion.get_future();

    bool accepted = false;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_AcceptingCommands.load() && !m_StopRequested.load()) {
            m_Commands.push_back(std::move(command));
            accepted = true;
        }
    }
    if (!accepted) {
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_INVALID_STATE,
                           stage,
                           "host is not accepting commands");
        return -1;
    }
    m_CommandCondition.notify_one();

    try {
        return completion.get();
    } catch (...) {
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_INIT_FAILED,
                           stage,
                           "runtime command completion failed");
        return -1;
    }
}

void EngineHost::PerformEmergencyTeardown() noexcept {
    bool success = true;
    const bool contextCurrent = m_GraphicsFactory &&
                                 m_GraphicsFactory->MakePersistentContextCurrent();
    if (!contextCurrent) success = false;
    if (!TeardownRuntimeResources()) success = false;
    if (contextCurrent && m_GraphicsFactory &&
        !m_GraphicsFactory->UncurrentPersistentContext()) {
        success = false;
    }
    m_EmergencyTeardownCompleted = success;
}

int32_t EngineHost::InitializeGraphics(RuntimeResult* result) {
    try {
        if (!m_GraphicsFactory) {
            m_GraphicsFactory = std::make_unique<Engine::OpenGLGraphicsFactory>(true);
        }
        if (!m_GraphicsFactory->InitializePersistentHiddenContext(64, 64)) {
            const std::string error = m_GraphicsFactory->GetLastError();
            const int32_t stage = error.find("GLAD") != std::string::npos
                ? ENGINE_HOST_STAGE_GLAD
                : (error.find("GLFW") != std::string::npos
                       ? ENGINE_HOST_STAGE_PLATFORM
                       : ENGINE_HOST_STAGE_GL_CONTEXT);
            TeardownGraphics();
            m_State = ENGINE_HOST_STATE_FAULTED;
            FillRejectedResult(result,
                               StatusForStage(stage),
                               stage,
                               error.empty() ? "persistent GL context initialization failed"
                                             : error.c_str());
            return -1;
        }
        return 0;
    } catch (const std::exception& exception) {
        TeardownGraphics();
        m_State = ENGINE_HOST_STATE_FAULTED;
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_GL_FAILED,
                           ENGINE_HOST_STAGE_GL_CONTEXT,
                           exception.what());
        return -1;
    } catch (...) {
        TeardownGraphics();
        m_State = ENGINE_HOST_STATE_FAULTED;
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_GL_FAILED,
                           ENGINE_HOST_STAGE_GL_CONTEXT,
                           "unknown persistent GL context exception");
        return -1;
    }
}

bool EngineHost::TeardownGraphics() noexcept {
    m_GraphicsTeardownAttempted = true;
    if (!m_GraphicsFactory) {
        m_GraphicsTeardownSucceeded = true;
        return true;
    }
    bool success = false;
    try {
        success = m_GraphicsFactory->ShutdownPersistentContext();
        m_LastMakeCurrentCount = m_GraphicsFactory->GetMakeCurrentCount();
        m_LastUncurrentCount = m_GraphicsFactory->GetUncurrentCount();
    } catch (...) {
        success = false;
    }
    m_GraphicsTeardownSucceeded = success;
    if (success) m_GraphicsFactory.reset();
    return success;
}

void EngineHost::RuntimeLoop() noexcept {
    try {
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_OwnerThreadId = std::this_thread::get_id();
            m_ThreadStarted = true;
        }
        m_LifecycleCondition.notify_all();

        for (;;) {
            std::shared_ptr<Command> command;
            {
                std::unique_lock<std::mutex> lock(m_Mutex);
                m_CommandCondition.wait(lock, [this]() {
                    return m_StopRequested.load() ||
                           m_EmergencyTeardownRequested.load() ||
                           !m_Commands.empty();
                });
                if (m_EmergencyTeardownRequested.load()) break;
                if (m_Commands.empty()) {
                    if (m_StopRequested.load()) break;
                    continue;
                }
                command = std::move(m_Commands.front());
                m_Commands.pop_front();
            }

            int32_t code = -1;
            try {
                code = command->operation();
             } catch (...) {
                 m_State = ENGINE_HOST_STATE_FAULTED;
                 m_AcceptingCommands = false;
                 m_StopRequested = true;
                 m_EmergencyTeardownRequested = true;
                 FillRejectedResult(command->result,
                                    StatusForStage(command->stage),
                                    command->stage,
                                    "runtime command threw an exception");
                 code = -1;
              }
             PublishSessionProofState();
             try {
                command->completion.set_value(code);
            } catch (...) {
            }

             if (m_StopRequested.load() ||
                 m_EmergencyTeardownRequested.load()) {
                 std::deque<std::shared_ptr<Command>> pending;
                 {
                     std::lock_guard<std::mutex> lock(m_Mutex);
                     pending.swap(m_Commands);
                 }
                 for (auto& pendingCommand : pending) {
                     FillRejectedResult(pendingCommand->result,
                                        StatusForStage(pendingCommand->stage),
                                        pendingCommand->stage,
                                        "runtime stopped before command execution");
                     try {
                         pendingCommand->completion.set_value(-1);
                     } catch (...) {
                     }
                 }
                 break;
             }
        }
    } catch (...) {
        m_State = ENGINE_HOST_STATE_FAULTED;
        std::deque<std::shared_ptr<Command>> pending;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_AcceptingCommands = false;
            m_StopRequested = true;
            m_EmergencyTeardownRequested = true;
            pending.swap(m_Commands);
        }
        m_LifecycleCondition.notify_all();
        for (auto& command : pending) {
            FillRejectedResult(command->result,
                               StatusForStage(command->stage),
                               command->stage,
                               "runtime thread stopped unexpectedly");
            try {
                command->completion.set_value(-1);
            } catch (...) {
            }
        }
    }

    if (m_EmergencyTeardownRequested.load()) {
        PerformEmergencyTeardown();
    }

    AbandonPendingEdits("runtime thread stopped before edit executed");

    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_AcceptingCommands = false;
        m_ThreadExited = true;
    }
    m_LifecycleCondition.notify_all();
}

int32_t EngineHost::MakeRuntimeContextCurrent() {
    if (!m_GraphicsFactory ||
        !m_GraphicsFactory->MakePersistentContextCurrent()) {
        RequestEmergencyStop();
        return -1;
    }
    return 0;
}

bool EngineHost::EnsureRuntimeSession() {
    if (m_Session) return true;
    if (!m_GraphicsFactory || !m_Application) return false;
    if (TestFailure("EDITOR_BRIDGE_FAIL_SESSION_ATTACH")) return false;
    try {
        m_Session = std::make_unique<EditorSession>(
            *m_GraphicsFactory, m_Application.get());
        m_Session->SetEventCallback([this](int32_t type, const char* payload) {
            ForwardEvent(type, m_Generation.load(), payload);
        });
        m_SessionAttached = m_Session->IsGraphicsReady();
        PublishSessionProofState();
        return m_SessionAttached.load();
    } catch (...) {
        m_Session.reset();
        m_SessionAttached = false;
        PublishSessionProofState();
        return false;
    }
}

bool EngineHost::QueryRuntimeMeshForTesting(
    const char* guidHex, int32_t* status, uint64_t* identity,
    uint64_t* payloadDigest) const {
    if (!m_MeshRuntimeScene || !guidHex || !status) return false;
    const Engine::ResourceGUID guid = Engine::ResourceGUID::FromHex(guidHex);
    if (guid.IsNull()) return false;
    if (const auto* entry = m_MeshRuntimeScene->FindForTesting(guid)) {
        *status = static_cast<int32_t>(Engine::MeshRuntimeStatus::Ready);
        if (identity) *identity = entry->key.identity;
        if (payloadDigest) *payloadDigest = entry->key.payloadDigest;
        return true;
    }
    if (const auto* failure = m_MeshRuntimeScene->FindFailureForTesting(guid)) {
        *status = static_cast<int32_t>(failure->status);
        return true;
    }
    return false;
}

bool EngineHost::LastProductionUsedRenderGraphForTesting() const {
    return m_Application ?
               m_Application->LastProductionUsedRenderGraph()
           : false;
}

bool EngineHost::LastProductionAOPostRanForTesting() const {
    return m_Application ? m_Application->LastProductionAOPostRanForTesting()
                         : false;
}

uint32_t EngineHost::ProductionOverlayMaskForTesting() const {
    return m_Application ? m_Application->ProductionOverlayMask() : 0u;
}

std::string EngineHost::ProductionWeightBoneNameForTesting() const {
    return m_Application ? m_Application->ProductionWeightBoneName()
                         : std::string();
}

float EngineHost::ProductionOverlayOpacityForTesting() const {
    return m_Application ? m_Application->ProductionOverlayOpacity() : 1.0f;
}

float EngineHost::ProductionOverlayTintRForTesting() const {
    return m_Application ? m_Application->ProductionOverlayTintR() : 1.0f;
}

float EngineHost::ProductionOverlayTintGForTesting() const {
    return m_Application ? m_Application->ProductionOverlayTintG() : 1.0f;
}

float EngineHost::ProductionOverlayTintBForTesting() const {
    return m_Application ? m_Application->ProductionOverlayTintB() : 1.0f;
}

float EngineHost::ProductionOverlayMarkerScaleForTesting() const {
    return m_Application ? m_Application->ProductionOverlayMarkerScale() : 1.0f;
}

float EngineHost::ProductionOverlayLineWidthForTesting() const {
    return m_Application ? m_Application->ProductionOverlayLineWidth() : 1.0f;
}

bool EngineHost::ProductionSSAOEnabledForTesting() const {
    return m_Application ? m_Application->ProductionSSAOEnabled() : false;
}

float EngineHost::ProductionSSAOStrengthForTesting() const {
    return m_Application ? m_Application->ProductionSSAOStrength() : 1.0f;
}

bool EngineHost::ProductionIBLActiveForTesting() const {
    return m_Application ? m_Application->ProductionIBLActive() : false;
}

void EngineHost::SetProductionIBLEnabledForTesting(bool enabled) {
    if (m_Application) m_Application->SetProductionIBLEnabled(enabled);
}

size_t EngineHost::GpuMeshCountForTesting() const {
    auto* renderer =
        m_Application ? m_Application->GetProduction3DMeshRenderer() : nullptr;
    return renderer ? renderer->GpuMeshCountForTesting() : 0;
}

bool EngineHost::QueryRuntimeMeshErrorForTesting(const char* guidHex,
                                                  char* out,
                                                  int32_t cap) const {
    if (!m_MeshRuntimeScene || !guidHex) return false;
    const Engine::ResourceGUID guid = Engine::ResourceGUID::FromHex(guidHex);
    if (guid.IsNull()) return false;
    if (const auto* failure =
            m_MeshRuntimeScene->FindFailureForTesting(guid)) {
        if (out && cap > 0) {
            int32_t copy =
                static_cast<int32_t>(failure->error.size());
            if (copy > cap - 1) copy = cap - 1;
            std::memcpy(out, failure->error.data(),
                        static_cast<size_t>(copy));
            out[copy] = 0;
        }
        return true;
    }
    return false;
}

void EngineHost::SetMeshGpuUploadFailureStageForTesting(int32_t stage) {
    Engine::MeshGpuCache::SetUploadFailureStageForTesting(
        static_cast<Engine::MeshGpuUploadStage>(stage));
}

void EngineHost::ApplyProjectEngineSettings() {
    if (!m_Application) return;
    m_Application->ResetEngineSettingsToDefaults();
    m_ProjectSettingsPath.clear();
    m_ProjectSettingsLastWrite = {};
    m_ProjectSettingsPollCounter = 0;
    if (!m_Session) return;
    const auto* root = m_Session->GetProjectRootForRuntime();
    if (!root) return;
    const auto resolved = root->Resolve("assets/config/engine_settings.json");
    if (!resolved.ok) return;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(resolved.path, ec) || ec) return;
    m_Application->LoadEngineSettingsSnapshot(resolved.path);
    const auto writeTime = std::filesystem::last_write_time(resolved.path, ec);
    if (!ec) {
        m_ProjectSettingsPath = resolved.path;
        m_ProjectSettingsLastWrite = writeTime;
    }
}

void EngineHost::PollProjectEngineSettings() {
    if (!m_Application || m_ProjectSettingsPath.empty()) return;
    if (!Engine::EngineSettingsFileChanged(m_ProjectSettingsPath,
                                           m_ProjectSettingsLastWrite)) {
        return;
    }
    m_Application->LoadEngineSettingsSnapshot(m_ProjectSettingsPath);
    Engine::Log::Info("[EditorBridge] project settings reloaded from {}",
                      m_ProjectSettingsPath);
}

void EngineHost::RefreshMeshRuntime() {
    m_MeshRuntimeScene.reset();
    m_MeshResolver.reset();
    if (!m_Session) return;
    const auto* root = m_Session->GetProjectRootForRuntime();
    const auto* revisions = m_Session->GetRevisionStoreForRuntime();
    if (!root || !revisions) return;
    m_MeshResolver = std::make_unique<Engine::Content::MeshAssetResolver>(
        *root, *revisions);
    if (!m_TextureGpuCache)
        m_TextureGpuCache = std::make_unique<Engine::TextureGpuCache>();
    m_MeshRuntimeScene = std::make_unique<Engine::MeshRuntimeScene>();
}

Engine::Scene* EngineHost::PresentationScene() const noexcept {
    if (!m_Session) return nullptr;
    if (Engine::Scene* runtime = m_Session->GetRuntimeScene()) return runtime;
    return m_Session->GetEditScene();
}

Engine::Scene* EngineHost::PresentationSceneForTesting() noexcept {
    return PresentationScene();
}

void EngineHost::SyncMeshRuntime() {
    if (!m_Session || !m_Application || !m_MeshResolver) return;
    Engine::Scene* scene = PresentationScene();
    if (!scene) return;
    Engine::MeshRenderer* renderer =
        m_Application->GetProduction3DMeshRenderer();
    if (!renderer) {
        if (!m_RenderContext ||
            !m_Application->InitProduction3DRenderResources(*m_RenderContext))
            return;
        renderer = m_Application->GetProduction3DMeshRenderer();
        if (!renderer) return;
    }
    if (!m_TextureGpuCache)
        m_TextureGpuCache = std::make_unique<Engine::TextureGpuCache>();
    if (!m_MeshRuntimeScene)
        m_MeshRuntimeScene = std::make_unique<Engine::MeshRuntimeScene>();
    m_MeshRuntimeScene->SetDependencies(m_MeshResolver.get(), renderer,
                                      m_TextureGpuCache.get(),
                                      m_GraphicsFactory.get());
    (void)m_MeshRuntimeScene->Sync(*scene);
}

void EngineHost::TeardownMeshRuntime() {
    if (m_MeshRuntimeScene) {
        m_MeshRuntimeScene->Unload();
        m_MeshRuntimeScene.reset();
    }
    if (m_TextureGpuCache) {
        (void)m_TextureGpuCache->Clear();
        m_TextureGpuCache.reset();
    }
    m_MeshResolver.reset();
}

int32_t EngineHost::InitializeRuntimeResources(RuntimeResult* result) {
    int32_t failureStage = ENGINE_HOST_STAGE_FBO;
    int32_t failureStatus = ENGINE_HOST_STATUS_GL_FAILED;
    try {
        if (!m_GraphicsFactory ||
            !m_GraphicsFactory->GetPersistentWindow()) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_GL_FAILED,
                               ENGINE_HOST_STAGE_GL_CONTEXT,
                               "persistent graphics owner is unavailable");
            return -1;
        }
        m_RenderContext = std::make_unique<Engine::OpenGLContext>(
            m_GraphicsFactory->GetPersistentWindow(),
            m_GraphicsFactory->GetGLContext());
        if (TestFailure("EDITOR_BRIDGE_FAIL_FBO")) {
            throw std::runtime_error("injected FBO initialization failure");
        }
        m_OffscreenFbo = std::make_unique<Engine::OpenGLFramebuffer>(
            m_GraphicsFactory->GetGLContext());
        m_OffscreenFbo->Resize(64, 64);
        if (!m_OffscreenFbo->IsValid()) {
            throw std::runtime_error("offscreen FBO is incomplete");
        }
        m_FboId = m_OffscreenFbo->GetFramebufferID();
        m_FboWidth = m_OffscreenFbo->GetWidth();
        m_FboHeight = m_OffscreenFbo->GetHeight();
        m_FboReady = true;

        failureStage = ENGINE_HOST_STAGE_ENGINE_SUBSYSTEM;
        failureStatus = ENGINE_HOST_STATUS_INIT_FAILED;
        if (TestFailure("EDITOR_BRIDGE_FAIL_APPLICATION_INIT")) {
            throw std::runtime_error("injected Application initialization failure");
        }
        m_Application = std::make_unique<Engine::Application>(
            *m_GraphicsFactory, true);
        if (!m_Application->InitializeHeadless()) {
            throw std::runtime_error("headless Application initialization failure");
        }
        // The headless Application has no IWindow; expose the host-owned GL
        // context so draw-call budgets, sinks and stats resolve to it.
        m_Application->SetExternalRenderContext(m_RenderContext.get());
        m_ApplicationReady = true;

        // ── HRC-3 P1：production presentation target + render 资源 ──
        //
        // 与上面的 64×64 探针 FBO **完全分离**：探针 FBO 保持原样（G2P-01 的既有证据
        // 一个字节都不改），presentation FBO 才是"真的画场景"的宿主目标（D4 已后置，
        // 尺寸固定，取自 capi.h 的单一来源常量）。
        failureStage = ENGINE_HOST_STAGE_FBO;
        failureStatus = ENGINE_HOST_STATUS_GL_FAILED;
        m_PresentationFbo = std::make_unique<Engine::OpenGLFramebuffer>(
            m_GraphicsFactory->GetGLContext());
        // 编译期常量现在只作为**初始值**：策略接管之后，尺寸由宿主上报的视口尺寸
        // 驱动（见 ApplyPresentationTargetSize）。常量不再是每帧都要满足的不变量。
        m_PresentationSizePolicy.Request(ENGINE_HOST_PRESENTATION_WIDTH,
                                         ENGINE_HOST_PRESENTATION_HEIGHT);
        m_PresentationFbo->Resize(m_PresentationSizePolicy.Width(),
                                   m_PresentationSizePolicy.Height());
        if (!m_PresentationFbo->IsValid()) {
            throw std::runtime_error("presentation FBO is incomplete");
        }
        // Slice E：默认尺寸的 target 有效；后续 resize 失败才会把它置为无效。
        m_PresentationTargetValid = true;
        // ⚠ P1.1 BLOCKED：production render 的 GL 资源（sprite-batch shader + VAO/VBO/EBO）
        // **暂不在 bootstrap 创建**。原因（实测，非推测）：这些对象的析构会无条件删除 GL name，
        // 而 host 拆除时未必持有 current context / 未必在创建线程上 —— 实测导致后续 host 的
        // GLFW 初始化失败（test_bridge 从 41/41 退化）。sprite 管线的片元级根因未定位之前，
        // 不引入这些跨线程 GL 资源。渲染入口、presentation target、测试 seam 仍保留，
        // 待 P1.1 修好管线后在**runtime 线程上**创建（见 Application 侧注释）。


        failureStage = ENGINE_HOST_STAGE_SESSION;
        failureStatus = ENGINE_HOST_STATUS_SESSION_FAILED;
        if (!EnsureRuntimeSession()) {
            throw std::runtime_error("runtime session attach failed");
        }
        UpdateGlobalProofState();
        PublishSessionProofState();
        m_ReadbackVerified = false;
        return 0;
    } catch (const std::exception& exception) {
        TeardownRuntimeResources();
        m_State = ENGINE_HOST_STATE_FAULTED;
        FillRejectedResult(result,
                           failureStatus,
                           failureStage,
                           exception.what());
        return -1;
    } catch (...) {
        TeardownRuntimeResources();
        m_State = ENGINE_HOST_STATE_FAULTED;
        FillRejectedResult(result,
                           failureStatus,
                           failureStage,
                           "unknown runtime resource initialization failure");
        return -1;
    }
}

bool EngineHost::TeardownRuntimeResources() noexcept {
    bool success = true;
    TeardownMeshRuntime();
    if (m_Session) {
        try {
            m_Session->SetEventCallback(nullptr);
        } catch (...) {
            success = false;
        }
        try {
            m_Session->Stop();
        } catch (...) {
            success = false;
        }
        PublishSessionProofState();
        try {
            m_Session.reset();
        } catch (...) {
            success = false;
        }
    }
    m_SessionAttached = false;
    PublishSessionProofState();
    // v1.41: release the WGL interop object / GL texture before the
    // presentation FBO and the GL context itself are destroyed.
    try {
        m_SharedTextureProducer.reset();
    } catch (...) {
        success = false;
    }
    m_SharedTextureGenerationBase = 0;
    m_SharedTextureProbeAttempted = false;
    if (m_OffscreenFbo) {
    try {
    m_OffscreenFbo.reset();
    } catch (...) {
    success = false;
    }
    }
    // HRC-3 P1：presentation target 与探针 FBO 同序释放（都在 GL 资源销毁之前）。
    if (m_PresentationFbo) {
    try {
    CancelAsyncPresentationReadback(true);
    TeardownGameViewSurface();
    m_PresentationFbo.reset();
    } catch (...) {
    success = false;
    }
    m_LastProductionRenderableCount = 0;
    }
    TeardownPresentationSurface();

    m_FboReady = false;
    m_FboId = 0;
    m_FboWidth = 0;
    m_FboHeight = 0;
    if (m_Application) {
        try {
            m_Application->Shutdown();
            m_Application.reset();
        } catch (...) {
            success = false;
        }
    }
    m_ApplicationReady = false;
    m_ReadbackVerified = false;
    if (m_RenderContext) {
        try {
            m_RenderContext.reset();
        } catch (...) {
            success = false;
        }
    }
    UpdateGlobalProofState();
    PublishSessionProofState();
    return success;
}

void EngineHost::TeardownPresentationSurface() noexcept {
    try {
        if (!m_PresentationSurface) return;
        m_PresentationSurface.reset();
        m_PresentHwnd = 0;
        m_PresentWidth = 0;
        m_PresentHeight = 0;
        m_PresentStatus = 0;
        ++m_PresentSurfaceGeneration;
    } catch (...) {
        // Fail-soft: teardown must never abort the GL runtime shutdown path.
    }
}

int32_t EngineHost::ConfigurePresentationSurface(
    int32_t backend, uint64_t hwnd, uint32_t width, uint32_t height,
    RuntimeResult* result) {
    if (backend == 0) {
        TeardownPresentationSurface();
        FillRejectedResult(result, ENGINE_HOST_STATUS_SUCCESS,
                           ENGINE_HOST_STAGE_ENGINE_SUBSYSTEM,
                           "presentation surface detached");
        return 0;
    }
    if (backend != 2 || hwnd == 0 || width == 0 || height == 0) {
        m_PresentStatus = 1;
        FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                           ENGINE_HOST_STAGE_ENGINE_SUBSYSTEM,
                           "invalid presentation surface request");
        return -1;
    }

    auto surface = EngineHostBridge::PresentationSurfaceD3D12::Create(hwnd, width, height);
    if (!surface) {
        m_PresentStatus = 1;
        FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                           ENGINE_HOST_STAGE_ENGINE_SUBSYSTEM,
                           "D3D12 presentation surface unavailable");
        return -1;
    }

    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_PresentationSurface = std::move(surface);
        m_PresentHwnd = hwnd;
        m_PresentWidth = width;
        m_PresentHeight = height;
    }
    m_PresentStatus = 0;
    ++m_PresentSurfaceGeneration;
    FillRejectedResult(result, ENGINE_HOST_STATUS_SUCCESS,
                       ENGINE_HOST_STAGE_ENGINE_SUBSYSTEM,
                       "D3D12 presentation surface attached");
    return 0;
}

int32_t EngineHost::FetchPresentationSurfaceState(
    uint8_t* out, int32_t capacity, RuntimeResult* result) {
    if (!out || capacity < static_cast<int32_t>(sizeof(PresentationSurfaceStateV1))) {
        FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                           ENGINE_HOST_STAGE_ENGINE_SUBSYSTEM,
                           "presentation surface state capacity too small");
        return -1;
    }
    PresentationSurfaceStateV1 state{};
    state.struct_size = sizeof(state);
    state.version = 1;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        state.backend = m_PresentationSurface ? 2u : 0u;
        state.available = m_PresentationSurface ? 1u : 0u;
        state.hwnd = m_PresentHwnd;
        state.width = m_PresentWidth;
        state.height = m_PresentHeight;
    }
    if (m_PresentationSurface) {
        state.buffer_count = m_PresentationSurface->BufferCount();
        state.back_buffer_index = m_PresentationSurface->BackBufferIndex();
    }
    state.surface_generation = m_PresentSurfaceGeneration;
    state.frame_count = m_PresentCount.load(std::memory_order_acquire);
    state.present_status = m_PresentStatus;
    state.device_lost = m_PresentStatus == 2 ? 1u : 0u;
    std::memcpy(out, &state, sizeof(state));
    return static_cast<int32_t>(sizeof(state));
}

int32_t EngineHost::FetchPresentationSharedTexture(
    uint8_t* out, int32_t capacity, RuntimeResult* result) {
    if (!out || capacity <
            static_cast<int32_t>(sizeof(PresentationSharedTextureV1))) {
        FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                           ENGINE_HOST_STAGE_ENGINE_SUBSYSTEM,
                           "presentation shared texture capacity too small");
        return -1;
    }
    PresentationSharedTextureV1 state{};
    state.struct_size = sizeof(state);
    state.version = 1;
    state.format = 0;

    uint32_t targetWidth = 0;
    uint32_t targetHeight = 0;
    bool hasPresentationTarget = false;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_PresentationFbo) {
            targetWidth = m_PresentationFbo->GetWidth();
            targetHeight = m_PresentationFbo->GetHeight();
            hasPresentationTarget = targetWidth > 0 && targetHeight > 0;
        } else {
            targetWidth = m_PresentWidth;
            targetHeight = m_PresentHeight;
        }
    }

    // The D3D11/WGL producer is created lazily on the first capability probe.
    // `available == 1` is only ever reported after a real keyed-mutex texture
    // was created; a machine without WGL_NV_DX_interop2 keeps status 1 and the
    // PBO readback path, so this is never a static "supported" flag.
    if (hasPresentationTarget && m_GraphicsFactory &&
        !m_SharedTextureProbeAttempted) {
        if (m_GraphicsFactory->MakePersistentContextCurrent()) {
            auto& gl = m_GraphicsFactory->GetGLContext();
            // Keep reported generations monotonic across producer recreation
            // (device lost / resize fallback) so consumers cannot alias a stale
            // imported handle with a fresh producer.
            if (m_SharedTextureProducer) {
                m_SharedTextureGenerationBase +=
                    m_SharedTextureProducer->Generation();
                m_SharedTextureProducer.reset();
            }
            m_SharedTextureProducer =
                EngineHostBridge::SharedTextureProducerD3D11::Create(
                    gl, targetWidth, targetHeight);
            m_SharedTextureProbeAttempted = true;
            m_GraphicsFactory->UncurrentPersistentContext();
        }
    }

    if (m_SharedTextureProducer && m_SharedTextureProducer->IsAvailable()) {
        state.backend = 3u; // GL presentation via D3D11/WGL interop
        state.available = 1u;
        state.handle = m_SharedTextureProducer->SharedHandle();
        state.width = m_SharedTextureProducer->Width();
        state.height = m_SharedTextureProducer->Height();
        state.format = m_SharedTextureProducer->Format();
        state.generation = m_SharedTextureGenerationBase +
                           m_SharedTextureProducer->Generation();
        state.frame_id = m_SharedTextureProducer->FrameId();
        state.status = 0u;
    } else {
        state.backend = 0u;
        state.available = 0u;
        state.handle = 0;
        state.width = targetWidth;
        state.height = targetHeight;
        state.generation = m_SharedTextureProducer
                               ? m_SharedTextureGenerationBase +
                                     m_SharedTextureProducer->Generation()
                               : m_PresentSurfaceGeneration;
        state.frame_id = m_FrameId.load();
        state.status = m_SharedTextureProducer
                           ? m_SharedTextureProducer->Status()
                           : 1u;
    }
    std::memcpy(out, &state, sizeof(state));
    return static_cast<int32_t>(sizeof(state));
}

void EngineHost::PresentD3D12Frame() noexcept {
    auto* surface = m_PresentationSurface.get();
    if (!surface) return;
    try {
        if (surface->Present()) {
            m_PresentCount.fetch_add(1, std::memory_order_release);
            m_PresentStatus = 0;
        } else if (surface->IsDeviceLost()) {
            m_PresentStatus = 2;
        }
    } catch (...) {
        // Fail-soft: D3D12 present never aborts the GL frame publication.
    }
}

void EngineHost::UpdateGlobalProofState() noexcept {
    m_GlobalApplicationPresent.store(Engine::Application::GetInstance() != nullptr);
    m_GlobalTimeInitialized.store(Engine::Time::IsInitialized());
    m_GlobalSceneInitialized.store(Engine::SceneManager::IsInitialized());
    m_GlobalJobSystemPresent.store(Engine::JobSystem::IsInitialized());
    m_GlobalResourceManagerPresent.store(Engine::ResourceManager::Get() != nullptr);
    m_GlobalFileWatcherPresent.store(Engine::FileWatcher::Get() != nullptr);
}

void EngineHost::PublishSessionProofState() noexcept {
    std::lock_guard<std::mutex> proofLock(m_SessionProofMutex);
    m_SessionProofPresent.store(m_SessionAttached.load() ? 1 : 0);
    if (m_SessionAttached.load() && m_Session) {
        EditorSession::RuntimeStats stats;
        if (m_Session->GetRuntimeStats(&stats)) {
            m_SessionStopCount.store(stats.stopCount);
            m_SessionOnCreateCount.store(stats.onCreateCount);
            m_SessionOnDestroyCount.store(stats.onDestroyCount);
            m_SessionGameplayHandleCount.store(stats.gameplayHandleCount);
            m_SessionPlaying.store(stats.playing ? 1 : 0);
            m_SessionRuntimeScenePresent.store(stats.runtimeScenePresent ? 1 : 0);
            m_SessionScriptValid.store(stats.scriptValid ? 1 : 0);
            m_SessionCallbackAttached.store(stats.callbackAttached ? 1 : 0);
            m_SessionGameplayScenePresent.store(stats.gameplayScenePresent ? 1 : 0);
            m_SessionHudDirty.store(stats.hudDirty ? 1 : 0);
        }
    } else {
        m_SessionGameplayHandleCount.store(0);
        m_SessionPlaying.store(0);
        m_SessionRuntimeScenePresent.store(0);
        m_SessionScriptValid.store(0);
        m_SessionCallbackAttached.store(0);
    }
    m_SessionGameplayScenePresent.store(
        Engine::Scripting::GameplayAPI::HasScene() ? 1 : 0);
    m_SessionGameplayHandleCount.store(
        Engine::Scripting::GameplayAPI::HandleCount());
    m_SessionHudDirty.store(Engine::Scripting::ScriptAPI::HasHudText() ? 1 : 0);
    m_SessionAllocatorPresent.store(
        Engine::Application::IsSubsystemAllocatorPresent() ? 1 : 0);
}

int32_t EngineHost::Initialize(RuntimeResult* result) {
    std::lock_guard<std::mutex> lifecycleLock(m_LifecycleMutex);
    if (m_State.load() != ENGINE_HOST_STATE_CREATED) {
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_INVALID_STATE,
                           ENGINE_HOST_STAGE_BOOTSTRAP,
                           "host is not in the created state");
        return -1;
    }

    m_State = ENGINE_HOST_STATE_BOOTSTRAPPING;
    m_Generation = 1;
    m_AcceptingCommands = true;
    m_StopRequested = false;
    m_ThreadStarted = false;
    m_ThreadExited = false;
    m_EmergencyTeardownRequested = false;
    m_EmergencyTeardownCompleted = false;
    m_GraphicsTeardownAttempted = false;
    m_GraphicsTeardownSucceeded = false;
    m_LifecycleTimedOut = false;
    m_ShutdownComplete = false;

    if (InitializeGraphics(result) != 0) {
        m_AcceptingCommands = false;
        return -1;
    }
    if (!m_GraphicsFactory->UncurrentPersistentContext()) {
        TeardownGraphics();
        m_State = ENGINE_HOST_STATE_FAULTED;
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_GL_FAILED,
                           ENGINE_HOST_STAGE_GL_CONTEXT,
                           "failed to un-current persistent context before runtime start");
        m_AcceptingCommands = false;
        return -1;
    }

    try {
        m_RuntimeThread = std::jthread(&EngineHost::RuntimeLoop, this);
        bool startupReady = false;
        {
            std::unique_lock<std::mutex> lock(m_Mutex);
            startupReady = m_LifecycleCondition.wait_for(
                lock,
                kRuntimeStartupTimeout,
                [this]() {
                    return m_ThreadStarted || m_ThreadExited;
                });
        }
        if (!startupReady) {
            m_LifecycleTimedOut = true;
            RequestEmergencyStop();
            WaitForRuntimeExit(kRuntimeShutdownTimeout);
            throw std::runtime_error("runtime thread startup timed out");
        }
        if (!m_ThreadStarted) {
            throw std::runtime_error("runtime thread exited before startup");
        }
    } catch (const std::exception& exception) {
        m_AcceptingCommands = false;
        m_StopRequested = true;
        m_State = ENGINE_HOST_STATE_FAULTED;
        SetResult(result,
                  ENGINE_HOST_STATUS_INIT_FAILED,
                  ENGINE_HOST_STAGE_BOOTSTRAP,
                  0,
                  exception.what(),
                  ENGINE_HOST_STATE_FAULTED);
        return -1;
    } catch (...) {
        m_AcceptingCommands = false;
        m_StopRequested = true;
        m_State = ENGINE_HOST_STATE_FAULTED;
        SetResult(result,
                  ENGINE_HOST_STATUS_INIT_FAILED,
                  ENGINE_HOST_STAGE_BOOTSTRAP,
                  0,
                  "runtime thread creation failed",
                  ENGINE_HOST_STATE_FAULTED);
        return -1;
    }

    std::shared_ptr<Command> bootstrap;
    std::future<int32_t> bootstrapCompletion;
    try {
        m_BootstrapResult = {};
        bootstrap = std::make_shared<Command>();
        bootstrap->result = &m_BootstrapResult;
        bootstrap->stage = ENGINE_HOST_STAGE_BOOTSTRAP;
        bootstrap->operation = [this]() {
            if (!m_GraphicsFactory ||
                !m_GraphicsFactory->MakePersistentContextCurrent()) {
                const std::string error = m_GraphicsFactory
                    ? m_GraphicsFactory->GetLastError()
                    : "persistent graphics owner is unavailable";
                if (m_GraphicsFactory) {
                    m_GraphicsFactory->UncurrentPersistentContext();
                }
                m_State = ENGINE_HOST_STATE_FAULTED;
                m_AcceptingCommands = false;
                m_EmergencyTeardownRequested = true;
                m_StopRequested = true;
                FillRejectedResult(&m_BootstrapResult,
                                   ENGINE_HOST_STATUS_GL_FAILED,
                                   ENGINE_HOST_STAGE_GL_CONTEXT,
                                   error.empty() ? "failed to activate persistent context"
                                                 : error.c_str());
                return -1;
            }
            if (InitializeRuntimeResources(&m_BootstrapResult) != 0) {
                m_State = ENGINE_HOST_STATE_FAULTED;
                m_AcceptingCommands = false;
                m_EmergencyTeardownRequested = true;
                m_StopRequested = true;
                return -1;
            }
            SetResult(&m_BootstrapResult,
                      ENGINE_HOST_STATUS_SUCCESS,
                      ENGINE_HOST_STAGE_BOOTSTRAP,
                      0,
                      nullptr,
                      ENGINE_HOST_STATE_READY);
            m_State = ENGINE_HOST_STATE_READY;
            return 0;
        };
        bootstrapCompletion = bootstrap->completion.get_future();
        bool queued = false;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            if (m_AcceptingCommands.load() && !m_StopRequested.load() &&
                !m_ThreadExited) {
                m_Commands.push_back(std::move(bootstrap));
                queued = true;
            }
        }
        if (!queued) {
            throw std::runtime_error("runtime thread exited before bootstrap");
        }
    } catch (const std::exception& exception) {
        m_AcceptingCommands = false;
        m_StopRequested = true;
        m_State = ENGINE_HOST_STATE_FAULTED;
        SetResult(result,
                  ENGINE_HOST_STATUS_INIT_FAILED,
                  ENGINE_HOST_STAGE_BOOTSTRAP,
                  0,
                  exception.what(),
                  ENGINE_HOST_STATE_FAULTED);
        return -1;
    } catch (...) {
        m_AcceptingCommands = false;
        m_StopRequested = true;
        m_State = ENGINE_HOST_STATE_FAULTED;
        SetResult(result,
                  ENGINE_HOST_STATUS_INIT_FAILED,
                  ENGINE_HOST_STAGE_BOOTSTRAP,
                  0,
                  "failed to enqueue bootstrap",
                  ENGINE_HOST_STATE_FAULTED);
        return -1;
    }

    m_CommandCondition.notify_one();
    int32_t code = -1;
    bool bootstrapTimedOut = false;
    try {
        if (bootstrapCompletion.wait_for(kRuntimeStartupTimeout) !=
            std::future_status::ready) {
            bootstrapTimedOut = true;
            m_LifecycleTimedOut = true;
            RequestEmergencyStop();
            if (!WaitForRuntimeExit(kRuntimeShutdownTimeout) ||
                !JoinRuntimeIfExited()) {
                FillRejectedResult(result,
                                   ENGINE_HOST_STATUS_INIT_FAILED,
                                   ENGINE_HOST_STAGE_BOOTSTRAP,
                                   "runtime bootstrap did not exit before deadline");
                return -1;
            }
        }
        code = bootstrapCompletion.get();
    } catch (...) {
        code = -1;
    }
    if (bootstrapTimedOut) code = -1;
    if (code == 0) {
        if (result) *result = m_BootstrapResult;
    } else {
        m_State = ENGINE_HOST_STATE_FAULTED;
        if (result && m_BootstrapResult.struct_size != 0) {
            *result = m_BootstrapResult;
        } else {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_INIT_FAILED,
                               ENGINE_HOST_STAGE_BOOTSTRAP,
                               "runtime bootstrap failed");
        }
        RequestEmergencyStop();
        if (!WaitForRuntimeExit(kRuntimeShutdownTimeout) ||
            !JoinRuntimeIfExited()) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_INIT_FAILED,
                               ENGINE_HOST_STAGE_BOOTSTRAP,
                               "runtime bootstrap failure did not exit before deadline");
            return -1;
        }
        TeardownGraphics();
    }
    return code;
}

int32_t EngineHost::RejectUnimplemented(int32_t stage, RuntimeResult* result) {
    SetResult(result,
              ENGINE_HOST_STATUS_INVALID_STATE,
              stage,
              0,
              "operation is not available in the ABI skeleton",
              m_State.load());
    return -1;
}

int32_t EngineHost::OpenProject(const char* manifestPath,
                                 const char* scenePath,
                                 RuntimeResult* result) {
    return SubmitOpenProject(nullptr, manifestPath, scenePath, result);
}

int32_t EngineHost::OpenProjectRooted(const char* projectRoot,
                                      const char* manifestPath,
                                      const char* scenePath,
                                      RuntimeResult* result) {
    return SubmitOpenProject(projectRoot, manifestPath, scenePath, result);
}

int32_t EngineHost::SubmitOpenProject(const char* projectRoot,
                                      const char* manifestPath,
                                      const char* scenePath,
                                      RuntimeResult* result) {
    if (!result) return -1;
    const std::string root = projectRoot ? projectRoot : "";
    const std::string manifest = manifestPath ? manifestPath : "";
    const std::string scene = scenePath ? scenePath : "";
    return Submit([this, root, manifest, scene, result]() {
        if (MakeRuntimeContextCurrent() != 0) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_GL_FAILED,
                               ENGINE_HOST_STAGE_GL_CONTEXT,
                               "failed to make context current before opening project");
            return -1;
        }
        if (!EnsureRuntimeSession() || !m_Session) {
            if (m_GraphicsFactory) m_GraphicsFactory->UncurrentPersistentContext();
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_SESSION_FAILED,
                               ENGINE_HOST_STAGE_OPEN_PROJECT,
                               "runtime session is unavailable");
            return -1;
        }
        Engine::Log::SetContextId(m_ViewportRuntime.SceneGeneration());
        const bool opened = root.empty()
                                ? m_Session->OpenProject(manifest, scene)
                                : m_Session->OpenProjectRooted(root, manifest,
                                                               scene);
        if (!opened) {
            const std::string error = m_Session->GetLastError();
            if (m_GraphicsFactory) m_GraphicsFactory->UncurrentPersistentContext();
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_SESSION_FAILED,
                               ENGINE_HOST_STAGE_OPEN_PROJECT,
                               error.c_str());
            return -1;
        }
        m_LastDuplicatedEntityId.store(0);
        m_LastInstantiatedEntityId.store(0);
        ApplyProjectEngineSettings();
        TeardownMeshRuntime();
        RefreshMeshRuntime();
        if (!m_GraphicsFactory->UncurrentPersistentContext()) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_GL_FAILED,
                               ENGINE_HOST_STAGE_GL_CONTEXT,
                               "failed to un-current context after opening project");
            return -1;
        }
        SetResult(result,
                  ENGINE_HOST_STATUS_SUCCESS,
                  ENGINE_HOST_STAGE_SESSION,
                  0,
                  nullptr,
                  m_State.load());
        return 0;
    }, result, ENGINE_HOST_STAGE_OPEN_PROJECT);
}

int32_t EngineHost::Play(int32_t assetIndex, RuntimeResult* result) {
    if (!result) return -1;
    return Submit([this, assetIndex, result]() {
        if (MakeRuntimeContextCurrent() != 0) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_GL_FAILED,
                               ENGINE_HOST_STAGE_GL_CONTEXT,
                               "failed to make context current before play");
            return -1;
        }
        if (!m_Session) {
            if (m_GraphicsFactory) m_GraphicsFactory->UncurrentPersistentContext();
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_SESSION_FAILED,
                               ENGINE_HOST_STAGE_PLAY,
                               "runtime session is unavailable");
            return -1;
        }
        Engine::Log::SetContextId(m_ViewportRuntime.SceneGeneration());
        if (!m_Session->Play(assetIndex)) {
            const std::string error = m_Session->GetLastError();
            if (m_GraphicsFactory) m_GraphicsFactory->UncurrentPersistentContext();
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_SESSION_FAILED,
                               ENGINE_HOST_STAGE_PLAY,
                               error.c_str());
            return -1;
        }
        ++m_PlayCount;
        ++m_TransportGeneration;
        if (!m_GraphicsFactory->UncurrentPersistentContext()) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_GL_FAILED,
                               ENGINE_HOST_STAGE_GL_CONTEXT,
                               "failed to un-current context after play");
            return -1;
        }
        SetResult(result,
                  ENGINE_HOST_STATUS_SUCCESS,
                  ENGINE_HOST_STAGE_PLAY,
                  0,
                  nullptr,
                  m_State.load());
        return 0;
    }, result, ENGINE_HOST_STAGE_PLAY);
}

int32_t EngineHost::Reload(RuntimeResult* result) {
    if (!result) return -1;
    return Submit([this, result]() {
        if (MakeRuntimeContextCurrent() != 0) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_GL_FAILED,
                               ENGINE_HOST_STAGE_GL_CONTEXT,
                               "failed to make context current before reload");
            return -1;
        }
        if (!m_Session) {
            if (m_GraphicsFactory) m_GraphicsFactory->UncurrentPersistentContext();
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_SESSION_FAILED,
                               ENGINE_HOST_STAGE_PLAY,
                               "runtime session is unavailable");
            return -1;
        }
        if (TestFailure("EDITOR_BRIDGE_FAIL_RELOAD")) {
            m_Session->Stop();
            if (m_GraphicsFactory) m_GraphicsFactory->UncurrentPersistentContext();
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_SESSION_FAILED,
                               ENGINE_HOST_STAGE_PLAY,
                               "injected reload failure");
            return -1;
        }
        Engine::Log::SetContextId(m_ViewportRuntime.SceneGeneration());
        if (!m_Session->Reload()) {
            const std::string error = m_Session->GetRuntimeError();
            if (m_GraphicsFactory) m_GraphicsFactory->UncurrentPersistentContext();
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_SESSION_FAILED,
                               ENGINE_HOST_STAGE_PLAY,
                               error.c_str());
            return -1;
        }
        if (!m_GraphicsFactory->UncurrentPersistentContext()) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_GL_FAILED,
                               ENGINE_HOST_STAGE_GL_CONTEXT,
                               "failed to un-current context after reload");
            return -1;
        }
        SetResult(result,
                  ENGINE_HOST_STATUS_SUCCESS,
                  ENGINE_HOST_STAGE_PLAY,
                  0,
                  nullptr,
                  m_State.load());
        return 0;
    }, result, ENGINE_HOST_STAGE_PLAY);
}

int32_t EngineHost::Stop(RuntimeResult* result) {
    if (!result) return -1;
    // D3-H8-2：Stop 是 terminal teardown 的一种，必须作废 outstanding pick
    // （含「已受理但尚未 dispatch」的那个），否则 Stop 之后 Fetch 仍会成功
    // 返回旧结果，违反已冻结的 D3 teardown 语义。
    InvalidatePickResult("host stopped");
    if (m_State.load() == ENGINE_HOST_STATE_FAULTED) {
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_SHUTDOWN_FAILED,
                           ENGINE_HOST_STAGE_SHUTDOWN,
                           "host is faulted");
        return -1;
    }
    if (m_ShutdownComplete.load() ||
        (!m_RuntimeThread.joinable() && m_State.load() == ENGINE_HOST_STATE_STOPPED)) {
        SetResult(result,
                  ENGINE_HOST_STATUS_SUCCESS,
                  ENGINE_HOST_STAGE_SHUTDOWN,
                  0,
                  nullptr,
                  ENGINE_HOST_STATE_STOPPED);
        return 0;
    }
    return Submit([this, result]() {
        if (!m_Session || !m_Session->IsPlaying()) {
            SetResult(result,
                      ENGINE_HOST_STATUS_SKIPPED_NOT_PLAYING,
                      ENGINE_HOST_STAGE_SHUTDOWN,
                      0,
                      nullptr,
                      m_State.load());
            return 0;
        }
        if (MakeRuntimeContextCurrent() != 0) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_GL_FAILED,
                               ENGINE_HOST_STAGE_GL_CONTEXT,
                               "failed to make context current before stop");
            return -1;
        }
        Engine::Log::SetContextId(m_ViewportRuntime.SceneGeneration());
        m_Session->Stop();
        ++m_StopCount;
        ++m_TransportGeneration;
        if (!m_GraphicsFactory->UncurrentPersistentContext()) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_GL_FAILED,
                               ENGINE_HOST_STAGE_GL_CONTEXT,
                               "failed to un-current context after stop");
            return -1;
        }
        SetResult(result,
                  ENGINE_HOST_STATUS_SUCCESS,
                  ENGINE_HOST_STAGE_SHUTDOWN,
                  0,
                  nullptr,
                  m_State.load());
        return 0;
    }, result, ENGINE_HOST_STAGE_SHUTDOWN);
}

// HRC-3 P1.5：按宿主上报的视口尺寸驱动 presentation target。
//
// 尺寸的来源是 EditorSession —— Avalonia 侧调 EditorSession_SetViewportSize 时就
// 已经在那里落了一份，且同一次调用里已经把编辑器相机的 viewport 尺寸更新了
// （EditorSession.cpp 的 SetViewportSize）。因此这里读到的尺寸，其相机比例**已经**
// 与之对齐，不需要在这里再动一次相机：需求要的"同一次事务"由 host→session 那一跳
// 保证，本函数只负责让渲染目标追上那个尺寸。
//
// 不新增 ABI op：host→engine 的尺寸通道本来就存在，之前只是没人兑现它。
bool EngineHost::ApplyPresentationTargetSize() {
    if (!m_PresentationFbo || !m_Session) return false;

    int32_t hostWidth = 0;
    int32_t hostHeight = 0;
    m_Session->GetViewportSize(&hostWidth, &hostHeight);

    const auto decision = m_PresentationSizePolicy.Request(hostWidth, hostHeight);
    if (decision.decision != editor_bridge::PresentationTargetPolicy::Decision::Resize) {
        // Rejected（零尺寸/越界）或 Unchanged（重复尺寸）：策略已经保留了上一个
        // 有效尺寸，这里什么都不做，GL 资源保持不动。
        return false;
    }

    const int32_t previousWidth = static_cast<int32_t>(m_PresentationFbo->GetWidth());
    const int32_t previousHeight = static_cast<int32_t>(m_PresentationFbo->GetHeight());
    m_PresentationFbo->Resize(decision.width, decision.height);
    if (!m_PresentationFbo->IsValid()) {
        // 回滚：策略已经把新尺寸提交了，若不退回，下一帧会得到 Unchanged 而
        // **永远不会重试**这次失败的分配。退回旧尺寸让下一帧重新尝试。
        m_PresentationFbo->Resize(previousWidth, previousHeight);
        m_PresentationSizePolicy.Request(previousWidth, previousHeight);
        return false;
    }
    return true;
}

int32_t EngineHost::PumpOneFrame(float requestedDtSeconds, RuntimeResult* result) {    if (!result) return -1;
    return Submit([this, requestedDtSeconds, result]() {
        if (TestFailure("EDITOR_BRIDGE_FAIL_RUNTIME_COMMAND") ||
            TestFailure("EDITOR_BRIDGE_FAIL_FRAME")) {
            throw std::runtime_error("injected runtime command failure");
        }
        if (!std::isfinite(requestedDtSeconds) || requestedDtSeconds < 0.0f) {
            SetResult(result,
                      ENGINE_HOST_STATUS_TICK_FAULT,
                      ENGINE_HOST_STAGE_TICK,
                      0,
                      "dt must be finite and non-negative",
                      m_State.load());
            return -1;
        }
        if (MakeRuntimeContextCurrent() != 0) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_GL_FAILED,
                               ENGINE_HOST_STAGE_TICK,
                               "runtime resources are not ready");
            return -1;
        }
        if (++m_ProjectSettingsPollCounter >= 120) {
            m_ProjectSettingsPollCounter = 0;
            PollProjectEngineSettings();
        }
        // ── Slice E：在 current-context 窗口内、渲染**之前**应用 viewport 尺寸 ──
        // 顺序保证：FBO 尺寸 → 渲染 viewport → 读回 → frame header 全部同帧一致，
        // 因此不存在"新元数据 + 旧像素"。失败时本帧不发布（fail-closed）。
#if ENGINE_HOST_DEBUG_CONTROL
        MaybeInjectDebugSurfaceRecreate();
#endif
        // UI-EC EC-05 (v1.26): view mode touches GL state, so it is applied in
        // this current-context window before any draw happens.
        ApplyPendingPresentationState();
        ApplyPendingEditorCameraState();
        const int32_t viewportApply = ApplyPendingViewportSize(result);
        if (viewportApply != 0) {
            // 重建失败 ⇒ 本帧**不发布任何帧**：不渲染、不推进 frame id。
            // host 保持存活（不 teardown）；pending pick 在此结掉（NOT_READY）。
            // 结果用 SUCCESS + 诊断说明"这一帧没有发布"，这样 managed 侧不会把
            // 它当成 runtime fault 而停泵（停泵会让"保留最后一张 bitmap"失效）。
            m_Application->SetProductionPickPassEnabled(false);
            ServicePickRequestForFrame();
            if (m_GraphicsFactory) m_GraphicsFactory->UncurrentPersistentContext();
            SetResult(result,
                      ENGINE_HOST_STATUS_SUCCESS,
                      ENGINE_HOST_STAGE_FBO,
                      0,
                      "viewport resize failed; no frame was published (fail-closed)",
                      m_State.load());
            return 0;
        }
        // A7 pending-edit drain：仅在 context 已 current 的窗口内执行，
        // 且位于 Engine update 之前，使 edit 对本帧可见。
        DrainPendingEdits();
        if (!m_Application || !m_OffscreenFbo) {
            RequestEmergencyStop();
            if (m_GraphicsFactory) m_GraphicsFactory->UncurrentPersistentContext();
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_GL_FAILED,
                               ENGINE_HOST_STAGE_TICK,
                               "runtime resources are not ready");
            return -1;
        }
        const float effectiveDt = std::min(requestedDtSeconds,
                                             kMaxEffectiveDtSeconds);
        // Structured console metadata: logs emitted during this pump carry the
        // frame being published and the scene-generation context.
        Engine::Log::SetFrameId(m_FrameId.load() + 1);
        Engine::Log::SetContextId(m_ViewportRuntime.SceneGeneration());
        m_ReadbackVerified = false;
        m_LastFrameDrawCalls.store(0);
        m_LastFrameVertices.store(0);
        m_LastFrameTriangles.store(0);
        m_FrameEntityCount = 0;
        if (!m_Application->PumpOneFrame(effectiveDt)) {
            RequestEmergencyStop();
            if (m_GraphicsFactory) m_GraphicsFactory->UncurrentPersistentContext();
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_TICK_FAULT,
                               ENGINE_HOST_STAGE_ENGINE_SUBSYSTEM,
                               "Application frame pump failed");
            return -1;
        }
        // Console phys_pause / phys_speed and Application pause reasons must
        // gate the editor Play runtime too, not just Application's own
        // subsystem updates. Application::InternalUpdate already applies the
        // same rules to its OnUpdate/subsystems; mirror them for the session.
        const bool simulationPaused =
            m_Application && m_Application->IsSimulationPaused();
        const float timeScale = Engine::Time::GetTimeScale();
        const bool timeRunning =
            std::isfinite(timeScale) && timeScale > 0.0f;
        if (m_Session && m_Session->IsPlaying() && !simulationPaused &&
            timeRunning) {
            // EditorSession::RuntimeTick applies Time::GetTimeScale() exactly
            // once; pass the raw frame delta so EngineHost does not square it.
            const bool tickInjected = TestFailure("EDITOR_BRIDGE_FAIL_RUNTIME_TICK");
            if (tickInjected || !m_Session->RuntimeTick(effectiveDt)) {
                const std::string error = tickInjected
                    ? "injected runtime tick failure"
                    : (m_Session->GetRuntimeError().empty()
                           ? "runtime script tick failed"
                           : m_Session->GetRuntimeError());
                RequestEmergencyStop();
                if (m_GraphicsFactory) m_GraphicsFactory->UncurrentPersistentContext();
                FillRejectedResult(result,
                                   ENGINE_HOST_STATUS_TICK_FAULT,
                                   ENGINE_HOST_STAGE_TICK,
                                   error.c_str());
                return -1;
            }
            ++m_TickCount;
        }
        SyncMeshRuntime();
        m_OffscreenFbo->Clear(0.1f, 0.2f, 0.3f, 1.0f);
        uint8_t pixel[4] = {};
        if (!m_OffscreenFbo->ReadColorPixel(32, 32, pixel)) {
            RequestEmergencyStop();
            if (m_GraphicsFactory) m_GraphicsFactory->UncurrentPersistentContext();
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_GL_FAILED,
                               ENGINE_HOST_STAGE_FBO,
                               "offscreen FBO readback failed");
            return -1;
        }
        const bool pixelMatches =
            std::abs(static_cast<int>(pixel[0]) - 26) <= 1 &&
            std::abs(static_cast<int>(pixel[1]) - 51) <= 1 &&
            std::abs(static_cast<int>(pixel[2]) - 77) <= 1 &&
            std::abs(static_cast<int>(pixel[3]) - 255) <= 1;
        if (!pixelMatches) {
            RequestEmergencyStop();
            if (m_GraphicsFactory) m_GraphicsFactory->UncurrentPersistentContext();
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_GL_FAILED,
                               ENGINE_HOST_STAGE_FBO,
                               "offscreen FBO readback color mismatch");
            return -1;
        }
        m_ReadbackVerified = true;

        // ── HRC-3 P1：production scene render → presentation target ──
        //
        // 编排者职责（P1-H3）：由**既有** frame 驱动，render 本身归 Application 所有（P1-a）。
        //
        // ⚠ P1.1 BLOCKED（2026-09-28）：这条渲染路径目前**必须保持关闭**，原因有两条，
        // 都是实测结论而不是推测（完整分层证据见 docs/Editor-Avalonia-HRC3-P1-Blocked-Log.md）：
        //   B1 内容层：合法 draw（4 次 batch 提交、glError=0、常量色片元着色器）**不产生任何片元**，
        //      attachment 0/1 均为空 —— sprite 渲染管线本身是死代码，从未执行过。
        //   B2 状态层：一旦在每帧里真的跑这条路径，后续 host 的 GLFW 初始化会失败
        //      （test_bridge 由 41/41 退化为多项失败），即污染 HRC-2 冻结证据。
        // 因此在 P1.1 定位并修复根因之前，这里显式关闭；**不允许**为了让测试变绿而
        // 打开它，也不允许用 clear-only / default quad 伪造 scene proof。
        constexpr bool kEnableProductionSceneRender = true;
        // HRC-3 D3：只有本帧确实登记了 pick 请求才打开 pick pass（D3-C1 的同帧约束）。
        // 关闭状态是默认值，render 之后立刻复位（见下方 ServicePickRequestForFrame）。
        float hoverX = 0.0f;
        float hoverY = 0.0f;
        bool hoverInside = false;
        bool skippedHoverPickPass = false;
        const int32_t viewportLayout = m_ViewportLayout.load();
        const int32_t paneCount = PaneSlotCount(viewportLayout);
        const bool multiPane = paneCount > 1;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            hoverX = m_HoverState.lastX;
            hoverY = m_HoverState.lastY;
            hoverInside = m_HoverState.inside;
            if (hoverInside) {
                m_HoverState.hoverFrameId = m_FrameId.load() + 1;
                m_HoverState.surfaceGeneration =
                    m_ViewportRuntime.SurfaceGeneration();
                m_HoverState.sceneGeneration =
                    m_ViewportRuntime.SceneGeneration();
            }
            if (m_PickFrameRequest.active) {
                m_Application->SetProductionPickPassEnabled(true);
                ++m_HoverState.pickPassCount;
                const bool candidate = m_PickFrameRequest.regionPick
                    ? AnyMeshInPickRegion(m_PickFrameRequest)
                    : AnyMeshUnderPickRay(m_PickFrameRequest.x,
                                          m_PickFrameRequest.y);
                m_LastPickCpuCandidate.store(candidate);
                // Quad layout composites four Object-ID images into one
                // attachment; a per-point CPU candidate cannot gate the other
                // panes, so keep the GPU pass on and let the readback decide.
                m_Application->SetProduction3DPickEnabled(multiPane || candidate);
            } else if (hoverInside) {
                // VP3-C: hover uses the same Object-ID pass but never enqueues
                // a pick request, so capacity=1 / PICK_BUSY is unchanged.
                //
                // Performance gate: if the pointer, scene, surface, camera and
                // pane are all unchanged since the last sample, the previous
                // Object-ID attachment is already correct. Reusing it avoids
                // rasterizing the exact same IDs every static frame; the
                // highlight pass still runs from the cached token.
                const int32_t hoverSlot = m_ActiveViewportSlot.load();
                const Engine::EditorCamera* hoverCamera = nullptr;
                if (multiPane) {
                    hoverCamera = hoverSlot == 1
                                      ? m_Application->GetProduction3DCameraMutable()
                                      : ResolveSlotCamera(hoverSlot);
                } else {
                    hoverCamera = hoverSlot > 1
                                      ? ResolveSlotCamera(hoverSlot)
                                      : m_Application->GetProduction3DCamera();
                }
                const uint32_t hoverCameraRevision =
                    hoverCamera ? hoverCamera->GetStateRevision() : 0;
                const bool reusable =
                    !m_ProductionCameraInputPending &&
                    m_HoverState.cacheValid &&
                    m_HoverState.cachedQueryRevision ==
                        m_HoverState.queryRevision &&
                    m_HoverState.cachedSurfaceGeneration ==
                        m_HoverState.surfaceGeneration &&
                    m_HoverState.cachedSceneGeneration ==
                        m_HoverState.sceneGeneration &&
                    m_HoverState.cachedCameraRevision == hoverCameraRevision &&
                    m_HoverState.cachedActiveSlot ==
                        static_cast<uint32_t>(hoverSlot) &&
                    m_HoverState.cachedLayout == viewportLayout;
                if (reusable) {
                    skippedHoverPickPass = true;
                    m_Application->SetProductionPickPassEnabled(false);
                    m_Application->SetProduction3DPickEnabled(false);
                } else {
                    m_Application->SetProductionPickPassEnabled(true);
                    ++m_HoverState.pickPassCount;
                    const bool candidate = AnyMeshUnderPickRay(hoverX, hoverY);
                    m_LastPickCpuCandidate.store(candidate);
                    m_Application->SetProduction3DPickEnabled(multiPane || candidate);
                }
            } else {
                m_LastPickCpuCandidate.store(false);
                m_Application->SetProduction3DPickEnabled(false);
                m_Application->SetHoverHighlightEntity(0);
                m_HoverState.hoverEntityId = 0;
                m_HoverState.hoverObjectId = 0;
            }
        }
        if (kEnableProductionSceneRender && m_Session && PresentationScene()) {
            Engine::Scene* frameScene = PresentationScene();
            if (!frameScene) {
                if (m_GraphicsFactory) m_GraphicsFactory->UncurrentPersistentContext();
                FillRejectedResult(result,
                                   ENGINE_HOST_STATUS_INVALID_STATE,
                                   ENGINE_HOST_STAGE_FBO,
                                   "presentation scene is unavailable");
                return -1;
            }
            // HRC-3 P1.5：先让呈现目标追上宿主视口尺寸，再画。
            // 必须在下面 Clear → Bind → glViewport 之前重建 FBO，
            // 否则会画进上一尺寸的 attachment（画面被裁掉）。
            ApplyPresentationTargetSize();
            // 场景反序列化只保留 sprite GUID，不绑纹理 ⇒ RenderCommand::texture 全是 null
            // ⇒ SceneRenderer 会跳过全部 sprite。先做一次幂等绑定（纯读 GUID，不改语义）。
            if (frameScene == m_Session->GetEditScene())
                m_Session->BindEditSceneSpriteTextures();
            // v1.54: ephemeral drag overrides sit on top of the last
            // acked projection patch for this frame (and every frame
            // until cleared at drag end).
            ApplyTransformOverrides(frameScene);
            // v1.58: transport advances the scrub clock (edit scene is
            // not ticked), then the v1.56 scrub lock applies the pose.
            AdvanceAnimationTransport(frameScene, effectiveDt);
            // v1.56: edit-mode animation scrub lock (no-op while disabled).
            ApplyAnimationScrub(frameScene);
            // ── HRC-3 P1.1 根因修复（B1）────────────────────────────────────────
            // B1 根因：`OpenGLFramebuffer::Clear()` 的实现是 Bind → Clear → **Unbind**，
            // 因此旧顺序 `Bind(); Clear();` 在 Clear() 返回时已经把 target 换回默认帧缓冲，
            // 随后的 RenderProductionFrame() 就把片元画进了默认帧缓冲，presentation FBO
            // 只剩 clear 色 —— 而读回路径显式 Bind() 后读的是 presentation FBO，
            // 于是"draw target 与 read target 不一致"，表现为：合法 draw、glError 全 0、
            // renderables=9、batch 收数正常，但 presentation FBO 480,000/480,000 全 clear。
            //
            // 修法：**先 Clear()、再 Bind()**，让"清理 → 绑定 → viewport → 渲染 → 解绑"
            // 全程使用同一个 target。
            m_PresentationFbo->Clear(0.05f, 0.05f, 0.07f, 1.0f);
            m_PresentationFbo->Bind();
            m_GraphicsFactory->GetGLContext().Viewport(
                0, 0, m_PresentationFbo->GetWidth(), m_PresentationFbo->GetHeight());

            // UI-EC EC-05 (v1.26): take a non-destructive baseline of the frame
            // draw-call counter before the production sequence, so the value
            // reported by GET_DRAW_CALLS is this frame's submission count and
            // not an ever-growing total. The destructive reset stays owned by
            // the in-engine HUD.
            m_FrameDrawCallBaseline = m_RenderContext->GetDrawCallCount();
            m_FrameVertexBaseline = m_RenderContext->GetVertexCount();
            m_FrameTriangleBaseline = m_RenderContext->GetTriangleCount();

            // P8-G9: gradient + infinite grid backdrop is drawn per pane below.
            // Single layout draws it into the full frame; quad layout draws one
            // grid per pane with that pane's camera so each view stays coherent.
            const int32_t targetWidth =
                static_cast<int32_t>(m_PresentationFbo->GetWidth());
            const int32_t targetHeight =
                static_cast<int32_t>(m_PresentationFbo->GetHeight());
            auto& gl = m_GraphicsFactory->GetGLContext();
            gl.Viewport(0, 0, targetWidth, targetHeight);

            // ── 回归断言（B1 的可执行守卫）────────────────────────────────────────
            // 就在渲染边界上验证"即将被写入的 draw target 确实是 presentation FBO"。
            // 这不是修复手段（修复是上面的顺序更正），而是把当初失败的那条不变量
            // 变成可执行检查，使同类顺序回归立刻失败而不是静默产出 clear-only 帧。
            // 只读检查，不改任何 GL 状态、不引入新 ABI。
            {
                GLint currentDrawFbo = 0;
                m_GraphicsFactory->GetGLContext().GetIntegerv(
                    GL_DRAW_FRAMEBUFFER_BINDING, &currentDrawFbo);
                const GLint expectedFbo =
                    static_cast<GLint>(m_PresentationFbo->GetFramebufferID());
                if (currentDrawFbo != expectedFbo || expectedFbo == 0) {
                    RequestEmergencyStop();
                    if (m_GraphicsFactory) m_GraphicsFactory->UncurrentPersistentContext();
                    FillRejectedResult(result,
                                       ENGINE_HOST_STATUS_GL_FAILED,
                                       ENGINE_HOST_STAGE_FBO,
                                       "production render draw target is not the presentation FBO");
                    return -1;
                }
            }

            Engine::EditorCameraInput frameInput{};
            {
                std::lock_guard<std::mutex> lock(m_Mutex);
                frameInput = m_ProductionCameraInput;
                m_Application->SetProductionCameraInput(m_ProductionCameraInput);
                m_Application->SetProductionGizmoFlags(m_ProductionGizmoFlags);
                m_Application->SetProductionCursorPosition(
                    m_ProductionCursorPosition);
                m_Application->SetProductionGizmoBasis(
                    m_ProductionGizmoBasis[0], m_ProductionGizmoBasis[1],
                    m_ProductionGizmoBasis[2], m_ProductionGizmoBasisValid);
                m_Application->SetProductionCustomGizmo(
                    m_ProductionCustomGizmo);
                m_ProductionCameraInput.mouseDeltaX = 0.0f;
                m_ProductionCameraInput.mouseDeltaY = 0.0f;
                m_ProductionCameraInput.mouseWheel = 0.0f;
                m_ProductionCameraInputPending = false;
            }
            const int32_t activeSlot = m_ActiveViewportSlot.load();

            // Single layout keeps the frozen pass order: backdrop -> 2D sprites
            // -> 3D meshes. The backdrop is an opaque fullscreen pass, so it
            // must run before RenderProductionFrame or it would paint over the
            // sprite layer. Quad layout draws one backdrop per pane below.
            Engine::EditorCamera* singleActiveCamera = nullptr;
            if (!multiPane && activeSlot > 1) {
                singleActiveCamera = ResolveSlotCamera(activeSlot);
                if (singleActiveCamera) {
                    singleActiveCamera->SetViewportSize(
                        static_cast<float>(targetWidth),
                        static_cast<float>(targetHeight));
                    singleActiveCamera->SetExternalInput(frameInput);
                    singleActiveCamera->SetActive(true);
                    singleActiveCamera->ProcessInput(effectiveDt);
                    singleActiveCamera->OnUpdate(effectiveDt);
                }
            }
            if (!multiPane) {
                m_Application->RenderProductionViewportBackground(
                    targetWidth, targetHeight, singleActiveCamera);
            }

            // v1.34: single layout keeps one full-frame 2D pass. Quad defers the
            // 2D pass into each pane below so it is not painted over by that
            // pane's backdrop; the sprite camera then fits the pane aspect.
            bool rendered2D = false;
            if (!multiPane) {
                rendered2D = m_Application->RenderProductionFrame(
                    *m_RenderContext,
                    *frameScene,
                    targetWidth,
                    targetHeight);
            }
            m_Application->SetProductionRenderTargetFbo(
                m_PresentationFbo->GetFramebufferID());
            m_Application->SetProductionRenderTargetDepthTexture(
                m_PresentationFbo->GetDepthTextureID());
            m_Application->SetProductionSurfaceGeneration(
                m_ViewportRuntime.SurfaceGeneration());
            bool rendered3D = false;
            uint32_t rendered3DCount = 0;
            if (multiPane) {
                // v1.34/v1.40: compose independent cameras into one
                // presentation surface (2 panes for columns/rows, 4 for quad).
                // Every pane renders its own backdrop + 3D pass; the active
                // pane is the only one that consumes live navigation.
                // RenderProduction3DFrame clears depth full-frame and toggles
                // scissor internally, so the box + enable are re-applied per
                // pane and the pane viewport confines rasterization.
                //
                // v1.34: the RenderGraph mesh pass now receives the pane rectangle
                // in native bottom-left coordinates, so multi-pane no longer forces
                // the Direct renderer. Both paths confine rasterization to the pane.
                for (int32_t slot = 1; slot <= paneCount; ++slot) {
                    int32_t px = 0;
                    int32_t py = 0;
                    int32_t pw = 0;
                    int32_t ph = 0;
                    PaneRect(slot, viewportLayout, targetWidth, targetHeight,
                             &px, &py, &pw, &ph);
                    const int32_t glY = targetHeight - (py + ph);
                    gl.Viewport(px, glY, pw, ph);
                    gl.Scissor(px, glY, pw, ph);
                    gl.Enable(GL_SCISSOR_TEST);
                    gl.Clear(GL_DEPTH_BUFFER_BIT);

                    Engine::EditorCamera* paneCamera = nullptr;
                    if (slot == 1) {
                        // Slot 1 is the application's live camera. When it is
                        // active, pass null so RenderProduction3DFrame consumes
                        // the frame input exactly as the single-view path does;
                        // otherwise render through the override path so it does
                        // not steal the active pane's navigation.
                        Engine::EditorCamera* live =
                            m_Application->GetProduction3DCameraMutable();
                        if (live) {
                            live->SetViewportSize(static_cast<float>(pw),
                                                  static_cast<float>(ph));
                            live->OnUpdate(0.0f);
                        }
                        paneCamera = slot == activeSlot ? nullptr : live;
                    } else {
                        paneCamera = ResolveSlotCamera(slot);
                        if (paneCamera) {
                            paneCamera->SetViewportSize(
                                static_cast<float>(pw),
                                static_cast<float>(ph));
                            if (slot == activeSlot) {
                                paneCamera->SetExternalInput(frameInput);
                                paneCamera->SetActive(true);
                                paneCamera->ProcessInput(effectiveDt);
                                paneCamera->OnUpdate(effectiveDt);
                            } else {
                                paneCamera->OnUpdate(0.0f);
                            }
                        }
                    }
                    m_Application->RenderProductionViewportBackground(
                        pw, ph, paneCamera);
                    // The pane viewport/scissor confine the 2D pass; the ortho
                    // sprite camera is rebuilt for the pane aspect inside.
                    const bool pane2D = m_Application->RenderProductionFrame(
                        *m_RenderContext, *frameScene,
                        static_cast<uint32_t>(pw), static_cast<uint32_t>(ph));
                    rendered2D = rendered2D || pane2D;
                    const bool pane3D =
                        m_Application->RenderProduction3DFrame(
                            *m_RenderContext,
                            *frameScene,
                            pw,
                            ph,
                            effectiveDt,
                            true,
                            paneCamera,
                            /*advanceParticles=*/slot == 1,
                            px,
                            glY,
                            static_cast<uint32_t>(pw),
                            static_cast<uint32_t>(ph));
                    rendered3D = rendered3D || pane3D;
                    // Every pane renders the same mesh set; report the set size
                    // once instead of multiplying it by the pane count.
                    rendered3DCount =
                        m_Application->LastProduction3DRenderableCount();
                }
                gl.Disable(GL_SCISSOR_TEST);
                // Thin pane separators: 2 physical pixels so the split survives
                // downscaling without stealing a meaningful part of the view.
                // Only the splits the active layout actually has are drawn,
                // otherwise a columns layout would paint a stray horizontal
                // line through both panes.
                gl.Enable(GL_SCISSOR_TEST);
                gl.ClearColor(0.10f, 0.12f, 0.16f, 1.0f);
                const int32_t splitX =
                    PaneSplit(targetWidth, m_ViewportSplitX.load());
                const int32_t splitY =
                    PaneSplit(targetHeight, m_ViewportSplitY.load());
                if (viewportLayout == ENGINE_HOST_VIEWPORT_LAYOUT_QUAD ||
                    viewportLayout == ENGINE_HOST_VIEWPORT_LAYOUT_COLUMNS) {
                    gl.Scissor(splitX - 1, 0, 2, targetHeight);
                    gl.Clear(GL_COLOR_BUFFER_BIT);
                }
                if (viewportLayout == ENGINE_HOST_VIEWPORT_LAYOUT_QUAD ||
                    viewportLayout == ENGINE_HOST_VIEWPORT_LAYOUT_ROWS) {
                    gl.Scissor(0, targetHeight - splitY - 1, targetWidth, 2);
                    gl.Clear(GL_COLOR_BUFFER_BIT);
                }
                gl.Disable(GL_SCISSOR_TEST);
                gl.ClearColor(0.05f, 0.05f, 0.07f, 1.0f);
                gl.Viewport(0, 0, targetWidth, targetHeight);
            } else {
                rendered3D = m_Application->RenderProduction3DFrame(
                    *m_RenderContext,
                    *frameScene,
                    targetWidth,
                    targetHeight,
                    effectiveDt,
                    true,
                    singleActiveCamera);
                rendered3DCount =
                    m_Application->LastProduction3DRenderableCount();
            }
            // VP3-D: map shared-selection stable IDs to this frame's Object-ID
            // tokens before the combined highlight pass.
            UpdateSelectionHighlightTokens();
            // VP3-C: resolve hover from the just-written Object-ID attachment
            // while the presentation FBO is still bound, then draw the
            // screen-space highlight in the same frame. No pick request is
            // created and no result packet is published.
            uint32_t hoverObjectId = 0;
            uint64_t hoverEntityId = 0;
            if (hoverInside) {
                const Engine::EditorCamera* hoverCamera = nullptr;
                if (multiPane) {
                    hoverCamera = activeSlot == 1
                                      ? m_Application->GetProduction3DCameraMutable()
                                      : ResolveSlotCamera(activeSlot);
                } else {
                    hoverCamera = singleActiveCamera
                                      ? singleActiveCamera
                                      : m_Application->GetProduction3DCamera();
                }
                const uint32_t hoverCameraRevision =
                    hoverCamera ? hoverCamera->GetStateRevision() : 0;
                bool useCachedHover = false;
                {
                    std::lock_guard<std::mutex> lock(m_Mutex);
                    useCachedHover =
                        m_HoverState.cacheValid &&
                        m_HoverState.cachedQueryRevision ==
                            m_HoverState.queryRevision &&
                        m_HoverState.cachedSurfaceGeneration ==
                            m_HoverState.surfaceGeneration &&
                        m_HoverState.cachedSceneGeneration ==
                            m_HoverState.sceneGeneration &&
                        m_HoverState.cachedCameraRevision == hoverCameraRevision &&
                        m_HoverState.cachedActiveSlot ==
                            static_cast<uint32_t>(activeSlot) &&
                        m_HoverState.cachedLayout == viewportLayout;
                    if (useCachedHover) {
                        hoverObjectId = m_HoverState.cachedObjectId;
                        hoverEntityId = m_HoverState.cachedEntityId;
                    }
                }
                if (!useCachedHover && skippedHoverPickPass) {
                    // The pre-render gate reused the previous attachment; if
                    // the post-render keys changed anyway (e.g. a camera
                    // revision from an out-of-band update), a readback would
                    // sample stale IDs. Drop hover for this frame and let the
                    // next frame rebuild the attachment.
                    std::lock_guard<std::mutex> lock(m_Mutex);
                    m_HoverState.cacheValid = false;
                    m_HoverState.cachedObjectId = 0;
                    m_HoverState.cachedEntityId = 0;
                    hoverObjectId = 0;
                    hoverEntityId = 0;
                } else if (!useCachedHover) {
                    const auto hoverReadback = m_PresentationFbo->ReadPickPixel(
                        hoverX, hoverY, 0.0f, 0.0f);
                    if (hoverReadback.status ==
                        Engine::OpenGLFramebuffer::PickReadbackStatus::Hit) {
                        hoverObjectId = static_cast<uint32_t>(hoverReadback.entityId);
                        hoverEntityId = ResolveSceneEntityIdForObjectId(hoverObjectId);
                        if (hoverEntityId == 0) hoverObjectId = 0;
                    }
                    std::lock_guard<std::mutex> lock(m_Mutex);
                    m_HoverState.cachedObjectId = hoverObjectId;
                    m_HoverState.cachedEntityId =
                        static_cast<uint32_t>(hoverEntityId);
                    m_HoverState.cachedQueryRevision = m_HoverState.queryRevision;
                    m_HoverState.cachedSurfaceGeneration =
                        m_HoverState.surfaceGeneration;
                    m_HoverState.cachedSceneGeneration =
                        m_HoverState.sceneGeneration;
                    m_HoverState.cachedCameraRevision = hoverCameraRevision;
                    m_HoverState.cachedActiveSlot =
                        static_cast<uint32_t>(activeSlot);
                    m_HoverState.cachedLayout = viewportLayout;
                    m_HoverState.cacheValid = true;
                    ++m_HoverState.readbackCount;
                }
            } else {
                std::lock_guard<std::mutex> lock(m_Mutex);
                m_HoverState.cacheValid = false;
            }
            // ReadPickPixel restores ReadBuffer and unbinds the FBO; rebind
            // before the screen-space highlight writes attachment 0.
            m_PresentationFbo->Bind();
            {
                std::lock_guard<std::mutex> hoverLock(m_Mutex);
                m_HoverState.hoverObjectId = hoverObjectId;
                m_HoverState.hoverEntityId =
                    static_cast<uint32_t>(hoverEntityId);
            }
            m_Application->SetHoverHighlightEntity(hoverObjectId);
            m_Application->RenderProductionObjectIdHighlight(
                m_PresentationFbo->GetPickTextureID(),
                m_PresentationFbo->GetFramebufferID(),
                m_PresentationFbo->GetWidth(),
                m_PresentationFbo->GetHeight());
            // The screen-space handle is drawn after the outline so it is not
            // tinted by the selection fill. v1.34: in quad layout the gizmo
            // follows the active pane camera inside that pane's rectangle, so
            // the managed hit test (which now also uses the pane projection)
            // and the native visual cannot drift apart.
            if (multiPane) {
                int32_t gizmoX = 0;
                int32_t gizmoY = 0;
                int32_t gizmoWidth = 0;
                int32_t gizmoHeight = 0;
                PaneRect(activeSlot, viewportLayout, targetWidth, targetHeight,
                         &gizmoX, &gizmoY, &gizmoWidth, &gizmoHeight);
                const int32_t gizmoGlY = targetHeight - (gizmoY + gizmoHeight);
                gl.Viewport(gizmoX, gizmoGlY, gizmoWidth, gizmoHeight);
                gl.Scissor(gizmoX, gizmoGlY, gizmoWidth, gizmoHeight);
                gl.Enable(GL_SCISSOR_TEST);
                const bool hoverInActivePane =
                    hoverInside &&
                    PaneAtPoint(hoverX, hoverY, targetWidth, targetHeight) ==
                        activeSlot;
                m_Application->SetScreenGizmoHover(
                    hoverX - static_cast<float>(gizmoX),
                    hoverY - static_cast<float>(gizmoY), hoverInActivePane);
                Engine::EditorCamera* gizmoCamera =
                    activeSlot == 1
                        ? m_Application->GetProduction3DCameraMutable()
                        : ResolveSlotCamera(activeSlot);
                m_Application->RenderProductionScreenGizmo(
                    static_cast<uint32_t>(gizmoWidth),
                    static_cast<uint32_t>(gizmoHeight), *frameScene,
                    gizmoCamera);
                gl.Disable(GL_SCISSOR_TEST);
                gl.Viewport(0, 0, targetWidth, targetHeight);
            } else {
                m_Application->SetScreenGizmoHover(hoverX, hoverY, hoverInside);
                m_Application->RenderProductionScreenGizmo(
                    m_PresentationFbo->GetWidth(),
                    m_PresentationFbo->GetHeight(),
                    *frameScene);
            }
            // UI-EC EC-05 (v1.26): publish this frame's submission count.
            // Non-destructive read: the HUD still owns the destructive reset.
            const uint32_t drawCallsNow = m_RenderContext->GetDrawCallCount();
            m_LastFrameDrawCalls.store(
                drawCallsNow >= m_FrameDrawCallBaseline
                    ? drawCallsNow - m_FrameDrawCallBaseline
                    : drawCallsNow);
            const uint32_t verticesNow = m_RenderContext->GetVertexCount();
            const uint32_t trianglesNow = m_RenderContext->GetTriangleCount();
            m_LastFrameVertices.store(
                verticesNow >= m_FrameVertexBaseline
                    ? verticesNow - m_FrameVertexBaseline
                    : verticesNow);
            m_LastFrameTriangles.store(
                trianglesNow >= m_FrameTriangleBaseline
                    ? trianglesNow - m_FrameTriangleBaseline
                    : trianglesNow);
            m_FrameDocumentRevision = m_Session
                ? m_Session->ProjectionRevision() : 0;
            m_FrameProjectionGeneration = m_Session
                ? m_Session->ProjectionGeneration() : 0;
            m_FrameSceneGeneration = m_ViewportRuntime.SceneGeneration();
            m_FrameSurfaceGeneration = m_ViewportRuntime.SurfaceGeneration();
            m_FrameEntityCount = m_Session && frameScene
                ? static_cast<uint32_t>(frameScene->GetTotalObjectCount())
                : 0;
            const bool rendered = rendered2D || rendered3D;
            m_PresentationFbo->Unbind();
            RefreshEditorCameraSnapshot();
            if (!rendered) {
                RequestEmergencyStop();
                if (m_GraphicsFactory) m_GraphicsFactory->UncurrentPersistentContext();
                FillRejectedResult(result,
                                   ENGINE_HOST_STATUS_GL_FAILED,
                                   ENGINE_HOST_STAGE_FBO,
                                   "production scene render produced no renderable frame");
                return -1;
            }
            m_LastProductionRenderableCount =
                m_Application->LastProductionRenderableCount() +
                rendered3DCount;
            // v1.41: publish the finished frame into the D3D11 keyed-mutex
            // texture while the GL context is still current. A false return
            // only means "consumer still owns the previous frame" or "the
            // producer went unavailable"; the PBO path below is unchanged.
            if (m_SharedTextureProducer &&
                m_SharedTextureProducer->IsAvailable()) {
                const uint64_t publishedFrame = m_FrameId.load() + 1;
                m_SharedTextureProducer->Publish(
                    gl, m_PresentationFbo->GetColorTextureID(),
                    m_PresentationFbo->GetWidth(),
                    m_PresentationFbo->GetHeight(), publishedFrame);
            }
        }

        // ── HRC-3 D3：本帧 pick 的第二阶段 ──
        // readback 必须发生在 production render **之后**、context 仍 current 时，
        // 这样 result 才真正绑定到渲染了 ID 的那一帧（D3-C1/D3-C4）。
        // 随后立刻关闭 pick pass：它只在"确实有请求"的那一帧运行（U2 冻结语义），
        // 不会变成每帧无条件开销。
        m_Application->SetProductionPickPassEnabled(false);
        m_Application->SetProduction3DPickEnabled(false);
        ServicePickRequestForFrame();
        RenderGameViewSurface();
        // EC-M2.1: queue the DMA copies while the runtime context is still
        // current, right after both surfaces were rendered. Start only when a
        // consumer is on the async path, so the synchronous path keeps its
        // exact previous cost and there is never an unused fence.
        if (m_AsyncPresentationUsed) {
            const uint64_t publishedFrame = m_FrameId.load() + 1;
            BeginAsyncReadback(m_AsyncReadback, *m_PresentationFbo, publishedFrame);
        }
        if (m_GameViewAsyncUsed && m_GameViewFbo && m_GameViewFbo->IsValid()) {
            const uint64_t publishedFrame = m_GameViewFrameId.load();
            if (publishedFrame != 0)
                BeginAsyncReadback(m_GameViewAsyncReadback, *m_GameViewFbo,
                                   publishedFrame);
        }

        if (!m_GraphicsFactory->UncurrentPersistentContext()) {
            RequestEmergencyStop();
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_GL_FAILED,
                               ENGINE_HOST_STAGE_GL_CONTEXT,
                               "failed to un-current context after frame");
            return -1;
        }
        ++m_FrameId;
        Engine::Log::SetFrameId(m_FrameId.load());
        SetResult(result,
                  m_Session && m_Session->IsPlaying()
                      ? ENGINE_HOST_STATUS_SUCCESS
                      : ENGINE_HOST_STATUS_SKIPPED_NOT_PLAYING,
                  ENGINE_HOST_STAGE_TICK,
                  0,
                  nullptr,
                  m_State.load());
        result->raw_dt_seconds = requestedDtSeconds;
        result->effective_dt_seconds = effectiveDt;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_LastFrameResult = *result;
        }
        return 0;
    }, result, ENGINE_HOST_STAGE_TICK);
}

int32_t EngineHost::CloseProject(RuntimeResult* result) {
    if (!result) return -1;
    return Submit([this, result]() {
        // 未执行的 GL edit 必须得到确定结论，不能静默丢弃。
        AbandonPendingEdits("project closed before edit executed");
        {
            // Slice E：未应用的 viewport 尺寸随 project 一起丢弃（下次 bootstrap
            // 会按默认尺寸重建 presentation target）。
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_PendingViewportSize = PendingViewportSize{};
            m_ViewportResizeRetries = 0;
        }
        if (MakeRuntimeContextCurrent() != 0) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_GL_FAILED,
                               ENGINE_HOST_STAGE_GL_CONTEXT,
                               "failed to make context current before close");
            return -1;
        }
        // Slice E：重建失败会让 presentation target 处于无效状态，且**无法**自动恢复
        // （旧资源已被销毁）。关 project 是明确的恢复点：把 target 重建回默认尺寸。
        if (m_PresentationFbo && !m_PresentationTargetValid.load()) {
            if (m_PresentationFbo->Resize(ENGINE_HOST_PRESENTATION_DEFAULT_WIDTH,
                                          ENGINE_HOST_PRESENTATION_DEFAULT_HEIGHT) &&
                m_PresentationFbo->IsValid()) {
                m_PresentationTargetValid = true;
                m_ReadbackVerified = false;
            }
        }
        TeardownMeshRuntime();
        if (m_Session) {
            m_Session->SetEventCallback(nullptr);
            m_Session->Stop();
            PublishSessionProofState();
            m_Session.reset();
        }
        m_SessionAttached = false;
        PublishSessionProofState();
        m_TickCount = 0;
        if (m_Application) m_Application->ResetEngineSettingsToDefaults();
        m_ProjectSettingsPath.clear();
        m_ProjectSettingsLastWrite = {};
        m_ProjectSettingsPollCounter = 0;
        if (!m_GraphicsFactory->UncurrentPersistentContext()) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_GL_FAILED,
                               ENGINE_HOST_STAGE_GL_CONTEXT,
                               "failed to un-current context after close");
            return -1;
        }
        SetResult(result,
                  ENGINE_HOST_STATUS_SUCCESS,
                  ENGINE_HOST_STAGE_SESSION,
                  0,
                  nullptr,
                  m_State.load());
        return 0;
    }, result, ENGINE_HOST_STAGE_OPEN_PROJECT);
}

int32_t EngineHost::Shutdown(RuntimeResult* result) {
    if (!IsCreationThread()) {
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_WRONG_THREAD,
                           ENGINE_HOST_STAGE_SHUTDOWN,
                           "shutdown must run on the creation thread");
        return -1;
    }
    if (IsOwnerThread()) {
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_WRONG_THREAD,
                           ENGINE_HOST_STAGE_SHUTDOWN,
                           "shutdown cannot run on the runtime thread");
        return -1;
    }

    std::lock_guard<std::mutex> lifecycleLock(m_LifecycleMutex);
    auto waitAndJoinRuntime = [this]() -> bool {
        if (!m_RuntimeThread.joinable()) return true;
        if (!WaitForRuntimeExit(kRuntimeShutdownTimeout)) {
            m_LifecycleTimedOut = true;
            RequestEmergencyStop();
            return false;
        }
        return JoinRuntimeIfExited();
    };

    if (m_State.load() == ENGINE_HOST_STATE_FAULTED) {
        RequestEmergencyStop();
        if (!waitAndJoinRuntime()) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_SHUTDOWN_FAILED,
                               ENGINE_HOST_STAGE_SHUTDOWN,
                               "runtime thread did not exit before shutdown deadline");
            return -1;
        }
        // HRC-3 P1.1 B2 修复 (a)：FAULTED 路径原本**只**调 TeardownGraphics()，
        // 于是 GL context / GLFW 先被销毁，Application 随后靠**隐式成员析构**释放，
        // 而成员声明顺序是 m_Application(254) < m_RenderContext(255) ⇒ 逆序析构让
        // **context 先死、Application 后死** ⇒ ~OpenGLSpriteBatch / ~OpenGLShader
        // 在无 current context 的情况下发出 glDelete*，污染进程，使同进程后续 host
        // 的 glfwInit() 失败。
        //
        // 修法：FAULTED 路径必须**先**做 runtime 资源拆除，**再**做 graphics/context 拆除。
        // 关键条件：不能假设 join 完成后 context 仍然 current —— 这里显式把它设为 current。
        bool runtimeTeardown = true;
        bool contextCurrent = m_GraphicsFactory &&
                              m_GraphicsFactory->MakePersistentContextCurrent();
        if (!contextCurrent) {
            runtimeTeardown = false;
        } else {
            runtimeTeardown = TeardownRuntimeResources();
            if (!m_GraphicsFactory->UncurrentPersistentContext()) {
                runtimeTeardown = false;
            }
        }
        const bool graphicsTeardown = TeardownGraphics();
        m_ShutdownComplete = false;
        m_TickCount = 0;
        m_FboId = 0;
        m_FboWidth = 0;
        m_FboHeight = 0;
        m_ApplicationReady = false;
        m_FboReady = false;
        m_SessionAttached = false;
        PublishSessionProofState();
        m_ReadbackVerified = false;
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_SHUTDOWN_FAILED,
                           ENGINE_HOST_STAGE_SHUTDOWN,
                           (!runtimeTeardown && !graphicsTeardown)
                               ? "host is faulted; runtime and graphics teardown both failed"
                               : (runtimeTeardown
                                      ? "host is already faulted"
                                      : "host is faulted and runtime resource teardown failed"));
        return -1;
    }

    if (!m_RuntimeThread.joinable()) {
        m_AcceptingCommands = false;
        const bool graphicsTeardown = TeardownGraphics();
        if (!graphicsTeardown) {
            m_State = ENGINE_HOST_STATE_FAULTED;
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_SHUTDOWN_FAILED,
                               ENGINE_HOST_STAGE_SHUTDOWN,
                               "persistent graphics carrier teardown failed");
            return -1;
        }
        m_State = ENGINE_HOST_STATE_STOPPED;
        m_ShutdownComplete = true;
        SetResult(result,
                  ENGINE_HOST_STATUS_SHUTDOWN_COMPLETE,
                  ENGINE_HOST_STAGE_SHUTDOWN,
                  0,
                  nullptr,
                  ENGINE_HOST_STATE_STOPPED);
        return 0;
    }

    bool threadExited = false;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        threadExited = m_ThreadExited;
    }
    if (threadExited) {
        if (!waitAndJoinRuntime()) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_SHUTDOWN_FAILED,
                               ENGINE_HOST_STAGE_SHUTDOWN,
                               "runtime thread did not exit before shutdown deadline");
            return -1;
        }
        if (!m_ShutdownComplete.load()) {
            m_State = ENGINE_HOST_STATE_FAULTED;
            const bool graphicsTeardown = TeardownGraphics();
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_SHUTDOWN_FAILED,
                               ENGINE_HOST_STAGE_SHUTDOWN,
                               graphicsTeardown
                                   ? "runtime thread exited before shutdown completed"
                                   : "runtime exited and graphics teardown failed");
            return -1;
        }
        SetResult(result,
                  ENGINE_HOST_STATUS_SHUTDOWN_COMPLETE,
                  ENGINE_HOST_STAGE_SHUTDOWN,
                  0,
                  nullptr,
                  ENGINE_HOST_STATE_STOPPED);
        return 0;
    }

    m_AcceptingCommands = false;
    std::shared_ptr<Command> command;
    std::future<int32_t> completion;
    try {
        command = std::make_shared<Command>();
        command->result = nullptr;
        command->stage = ENGINE_HOST_STAGE_SHUTDOWN;
        command->operation = [this]() {
            if (MakeRuntimeContextCurrent() != 0 ||
                (DrainRetiredPresentationSurfacesForShutdown(), false) ||
                !TeardownRuntimeResources() ||
                !m_GraphicsFactory ||
                !m_GraphicsFactory->UncurrentPersistentContext()) {
                m_State = ENGINE_HOST_STATE_FAULTED;
                m_AcceptingCommands = false;
                m_EmergencyTeardownRequested = true;
                SetDiagnostic("failed to tear down runtime resources");
                m_StopRequested = true;
                return -1;
            }
            SetDiagnostic(nullptr);
            m_State = ENGINE_HOST_STATE_STOPPED;
            m_StopRequested = true;
            return 0;
        };
        completion = command->completion.get_future();
        bool queued = false;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            if (!m_ThreadExited) {
                m_Commands.push_back(std::move(command));
                queued = true;
            }
        }
        if (!queued) {
            RequestEmergencyStop();
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_SHUTDOWN_FAILED,
                               ENGINE_HOST_STAGE_SHUTDOWN,
                               "runtime thread exited before shutdown");
            waitAndJoinRuntime();
            return -1;
        }
    } catch (...) {
        RequestEmergencyStop();
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_SHUTDOWN_FAILED,
                           ENGINE_HOST_STAGE_SHUTDOWN,
                           "failed to enqueue shutdown");
        waitAndJoinRuntime();
        return -1;
    }

    m_CommandCondition.notify_one();

    int32_t code = -1;
    bool completionTimedOut = false;
    try {
        if (completion.wait_for(kRuntimeShutdownTimeout) !=
            std::future_status::ready) {
            completionTimedOut = true;
            m_LifecycleTimedOut = true;
            RequestEmergencyStop();
            if (!waitAndJoinRuntime()) {
                FillRejectedResult(result,
                                   ENGINE_HOST_STATUS_SHUTDOWN_FAILED,
                                   ENGINE_HOST_STAGE_SHUTDOWN,
                                   "runtime thread did not exit before shutdown deadline");
                return -1;
            }
        }
        code = completion.get();
    } catch (...) {
        code = -1;
    }
    if (completionTimedOut) code = -1;

    if (code != 0) RequestEmergencyStop();
    if (!waitAndJoinRuntime()) {
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_SHUTDOWN_FAILED,
                           ENGINE_HOST_STAGE_SHUTDOWN,
                           "runtime thread did not exit before shutdown deadline");
        return -1;
    }

    const bool graphicsTeardown = TeardownGraphics();
    if (code == 0) {
        if (!graphicsTeardown) {
            m_State = ENGINE_HOST_STATE_FAULTED;
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_SHUTDOWN_FAILED,
                               ENGINE_HOST_STAGE_SHUTDOWN,
                               "persistent graphics carrier teardown failed");
            return -1;
        }
        m_State = ENGINE_HOST_STATE_STOPPED;
        m_ShutdownComplete = true;
        SetResult(result,
                  ENGINE_HOST_STATUS_SHUTDOWN_COMPLETE,
                  ENGINE_HOST_STAGE_SHUTDOWN,
                  0,
                  nullptr,
                  ENGINE_HOST_STATE_STOPPED);
        return 0;
    }

    m_ShutdownComplete = false;
    if (!graphicsTeardown) {
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_SHUTDOWN_FAILED,
                           ENGINE_HOST_STAGE_SHUTDOWN,
                           "persistent graphics carrier teardown failed after runtime failure");
    } else {
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_SHUTDOWN_FAILED,
                           ENGINE_HOST_STAGE_SHUTDOWN,
                           "shutdown command failed");
    }
    return -1;
}

void EngineHost::RefreshEditorCameraSnapshot() {
    if (!m_Application) return;
    const auto* camera = m_Application->GetProduction3DCamera();
    if (!camera) return;
    EditorCameraState state{};
    state.struct_size = sizeof(EditorCameraState);
    state.state_revision = camera->GetStateRevision();
    state.projection = camera->GetProjectionType() ==
        Engine::CameraProjectionType::Orthographic ? 1 : 0;
    const auto position = camera->GetPosition();
    const auto focus = camera->GetFocusPoint();
    state.position_x = position.x;
    state.position_y = position.y;
    state.position_z = position.z;
    state.focus_x = focus.x;
    state.focus_y = focus.y;
    state.focus_z = focus.z;
    state.yaw = camera->GetYaw();
    state.pitch = camera->GetPitch();
    state.distance = camera->GetDistance();
    state.field_of_view = camera->GetFieldOfView();
    state.orthographic_size = camera->GetOrthographicSize();
    state.near_plane = camera->GetNearPlane();
    state.far_plane = camera->GetFarPlane();
    state.roll = camera->GetRoll();
    {
        std::lock_guard<std::mutex> lock(m_CameraStateMutex);
        m_LastCameraState = state;
    }
    RefreshSlotCameraStates();
}
int32_t EngineHost::GetEditorCameraState(EditorCameraState* out) const {
    if (!out || out->struct_size != sizeof(EditorCameraState)) return -1;
    std::lock_guard<std::mutex> lock(m_CameraStateMutex);
    if (m_LastCameraState.struct_size != sizeof(EditorCameraState)) return -1;
    *out = m_LastCameraState;
    return 0;
}

ViewportResultEnvelope EngineHost::GetLastViewportResult() const {
    std::lock_guard<std::mutex> lock(m_CameraStateMutex);
    return m_ViewportRuntime.LastResult();
}

int32_t EngineHost::SetEditorCameraState(const EditorCameraState& state) {
    if (!IsValidEditorCameraState(state)) return -1;
    if (!m_ViewportRuntime.CanAcceptRequests()) return -1;
    std::lock_guard<std::mutex> lock(m_CameraStateMutex);
    auto previous = m_ViewportRuntime.FindOpen(ViewportRequestKind::CameraState);
    if (previous.has_value())
        m_ViewportRuntime.Complete(previous->request_sequence, previous->viewport_id,
                                   previous->surface_generation,
                                   previous->scene_generation,
                                   ViewportCompletionStatus::Stale);
    m_PendingCameraRequestSequence = m_ViewportRuntime.BeginRequest(
        1, ViewportRequestKind::CameraState,
        m_ViewportRuntime.SurfaceGeneration(), m_ViewportRuntime.SceneGeneration());
    m_PendingCameraState = state;
    m_CameraStatePending = true;
    return 0;
}

int32_t EngineHost::GetViewportCameraState(uint32_t viewportId,
                                           EditorCameraState* out) const {
    if (!out || viewportId == 0 ||
        viewportId > ENGINE_HOST_VIEWPORT_SLOT_COUNT) {
        return -1;
    }
    if (out->struct_size != sizeof(EditorCameraState)) return -1;
    if (viewportId == 1) {
        if (GetEditorCameraState(out) != 0) return -1;
        return 0;
    }
    std::lock_guard<std::mutex> lock(m_CameraStateMutex);
    const size_t slot = static_cast<size_t>(viewportId - 1);
    if (m_ViewportCameraSlotSet[slot]) {
        *out = m_ViewportCameraSlots[slot];
    } else {
        // An untouched slot reports the live camera so a new quad-view pane
        // starts from the current framing rather than an arbitrary default.
        if (m_LastCameraState.struct_size != sizeof(EditorCameraState))
            return -1;
        *out = m_LastCameraState;
    }
    return 0;
}

int32_t EngineHost::SetViewportCameraState(uint32_t viewportId,
                                           const EditorCameraState& state) {
    if (viewportId == 0 || viewportId > ENGINE_HOST_VIEWPORT_SLOT_COUNT)
        return -1;
    if (!IsValidEditorCameraState(state)) return -1;
    if (viewportId == 1) return SetEditorCameraState(state);
    std::lock_guard<std::mutex> lock(m_CameraStateMutex);
    const size_t slot = static_cast<size_t>(viewportId - 1);
    m_ViewportCameraSlots[slot] = state;
    m_ViewportCameraSlotSet[slot] = true;
    // v1.34: the stored snapshot must win over any pending live navigation on
    // the next frame, otherwise a managed write would be silently overwritten.
    m_ViewportSlotCameraDirty[slot] = true;
    return 0;
}

int32_t EngineHost::SetViewportLayout(int32_t layout, int32_t activeSlot) {
    if (layout != ENGINE_HOST_VIEWPORT_LAYOUT_SINGLE &&
        layout != ENGINE_HOST_VIEWPORT_LAYOUT_QUAD &&
        layout != ENGINE_HOST_VIEWPORT_LAYOUT_COLUMNS &&
        layout != ENGINE_HOST_VIEWPORT_LAYOUT_ROWS) {
        return -1;
    }
    // Two-pane layouts only expose camera slots 1 and 2; quad and single keep
    // the historical 1..4 range (single with slot >1 previews that snapshot).
    const int32_t slotLimit =
        (layout == ENGINE_HOST_VIEWPORT_LAYOUT_COLUMNS ||
         layout == ENGINE_HOST_VIEWPORT_LAYOUT_ROWS)
            ? 2 : ENGINE_HOST_VIEWPORT_SLOT_COUNT;
    if (activeSlot < 1 || activeSlot > slotLimit)
        return -1;
    m_ViewportLayout.store(layout);
    m_ActiveViewportSlot.store(activeSlot);
    // Re-apply the stored slot snapshots when entering/switching the composed
    // layout so panes show what the managed side last wrote, not a stale orbit.
    {
        std::lock_guard<std::mutex> lock(m_CameraStateMutex);
        for (size_t i = 1; i < ENGINE_HOST_VIEWPORT_SLOT_COUNT; ++i)
            m_ViewportSlotCameraDirty[i] = true;
    }
    return 0;
}

int32_t EngineHost::GetViewportLayout(int32_t* outLayout,
                                      int32_t* outActiveSlot) const {
    if (!outLayout || !outActiveSlot) return -1;
    *outLayout = m_ViewportLayout.load();
    *outActiveSlot = m_ActiveViewportSlot.load();
    return 0;
}

int32_t EngineHost::SetViewportSplit(float splitX, float splitY) {
    if (!std::isfinite(splitX) || !std::isfinite(splitY))
        return -1;
    constexpr float kMinSplit = 0.1f;
    constexpr float kMaxSplit = 0.9f;
    if (splitX < kMinSplit || splitX > kMaxSplit ||
        splitY < kMinSplit || splitY > kMaxSplit) {
        return -1;
    }
    m_ViewportSplitX.store(splitX);
    m_ViewportSplitY.store(splitY);
    return 0;
}

int32_t EngineHost::GetViewportSplit(float* outSplitX, float* outSplitY) const {
    if (!outSplitX || !outSplitY) return -1;
    *outSplitX = m_ViewportSplitX.load();
    *outSplitY = m_ViewportSplitY.load();
    return 0;
}

void EngineHost::ViewportLayoutForTest(int32_t* layout,
                                       int32_t* activeSlot) const {
    if (layout) *layout = m_ViewportLayout.load();
    if (activeSlot) *activeSlot = m_ActiveViewportSlot.load();
}

namespace {
/// Rounded split pixel shared by every pane consumer. Clamping keeps both
/// panes at least one pixel wide even on tiny presentation surfaces.
int32_t PaneSplit(int32_t extent, float ratio) {
    if (extent <= 1) return 0;
    const float clamped = std::max(0.0f, std::min(1.0f, ratio));
    const int32_t split =
        static_cast<int32_t>(std::floor(static_cast<float>(extent) * clamped));
    return std::max(1, std::min(extent - 1, split));
}

int32_t PaneSlotCount(int32_t layout) {
    if (layout == ENGINE_HOST_VIEWPORT_LAYOUT_COLUMNS ||
        layout == ENGINE_HOST_VIEWPORT_LAYOUT_ROWS) {
        return 2;
    }
    if (layout == ENGINE_HOST_VIEWPORT_LAYOUT_QUAD) return 4;
    return 1;
}
}  // namespace

void EngineHost::PaneRect(int32_t slot, int32_t layout, int32_t width,
                          int32_t height, int32_t* x, int32_t* y,
                          int32_t* outWidth, int32_t* outHeight) const {
    if (layout == ENGINE_HOST_VIEWPORT_LAYOUT_COLUMNS) {
        const int32_t splitX = PaneSplit(width, m_ViewportSplitX.load());
        const bool right = std::max(1, std::min(slot, 2)) == 2;
        if (x) *x = right ? splitX : 0;
        if (y) *y = 0;
        if (outWidth) *outWidth = right ? width - splitX : splitX;
        if (outHeight) *outHeight = height;
        return;
    }
    if (layout == ENGINE_HOST_VIEWPORT_LAYOUT_ROWS) {
        const int32_t splitY = PaneSplit(height, m_ViewportSplitY.load());
        const bool bottom = std::max(1, std::min(slot, 2)) == 2;
        if (x) *x = 0;
        if (y) *y = bottom ? splitY : 0;
        if (outWidth) *outWidth = width;
        if (outHeight) *outHeight = bottom ? height - splitY : splitY;
        return;
    }
    const int32_t fullX = 0;
    const int32_t fullY = 0;
    if (layout != ENGINE_HOST_VIEWPORT_LAYOUT_QUAD) {
        if (x) *x = fullX;
        if (y) *y = fullY;
        if (outWidth) *outWidth = width;
        if (outHeight) *outHeight = height;
        return;
    }
    const int32_t splitX = PaneSplit(width, m_ViewportSplitX.load());
    const int32_t splitY = PaneSplit(height, m_ViewportSplitY.load());
    const int32_t rightWidth = width - splitX;
    const int32_t bottomHeight = height - splitY;
    const int32_t index = std::max(0, std::min(slot, ENGINE_HOST_VIEWPORT_SLOT_COUNT) - 1);
    const bool right = (index % 2) != 0;
    const bool bottom = index >= 2;
    if (x) *x = right ? splitX : 0;
    if (y) *y = bottom ? splitY : 0;
    if (outWidth) *outWidth = right ? rightWidth : splitX;
    if (outHeight) *outHeight = bottom ? bottomHeight : splitY;
}

int32_t EngineHost::PaneAtPoint(float x, float y, int32_t width,
                                int32_t height) const {
    if (width <= 0 || height <= 0) return 1;
    const int32_t layout = m_ViewportLayout.load();
    if (layout == ENGINE_HOST_VIEWPORT_LAYOUT_COLUMNS) {
        const int32_t splitX = PaneSplit(width, m_ViewportSplitX.load());
        return x >= static_cast<float>(splitX) ? 2 : 1;
    }
    if (layout == ENGINE_HOST_VIEWPORT_LAYOUT_ROWS) {
        const int32_t splitY = PaneSplit(height, m_ViewportSplitY.load());
        return y >= static_cast<float>(splitY) ? 2 : 1;
    }
    if (layout != ENGINE_HOST_VIEWPORT_LAYOUT_QUAD) return 1;
    const int32_t splitX = PaneSplit(width, m_ViewportSplitX.load());
    const int32_t splitY = PaneSplit(height, m_ViewportSplitY.load());
    const bool right = x >= static_cast<float>(splitX);
    const bool bottom = y >= static_cast<float>(splitY);
    // Slots are 1 TL, 2 TR, 3 BL, 4 BR: the column adds 1, the row adds 2.
    return (bottom ? 2 : 0) + (right ? 1 : 0) + 1;
}

void EngineHost::ViewportPaneRectForTest(int32_t slot, int32_t* x, int32_t* y,
                                         int32_t* width,
                                         int32_t* height) const {
    PaneRect(slot, m_ViewportLayout.load(), PresentationTargetWidth(),
             PresentationTargetHeight(), x, y, width, height);
}

int32_t EngineHost::ViewportPaneAtPointForTest(float x, float y) const {
    return PaneAtPoint(x, y, PresentationTargetWidth(),
                       PresentationTargetHeight());
}

namespace {
void ApplyEditorCameraStateToCamera(Engine::EditorCamera& camera,
                                    const EditorCameraState& state) {
    camera.SetProjectionType(state.projection == 1
        ? Engine::CameraProjectionType::Orthographic
        : Engine::CameraProjectionType::Perspective);
    camera.SetFocusPoint(Engine::Vec3(state.focus_x, state.focus_y, state.focus_z));
    camera.SetYaw(state.yaw);
    camera.SetPitch(state.pitch);
    camera.SetRoll(state.roll);
    camera.SetDistance(state.distance);
    camera.SetFieldOfView(state.field_of_view);
    camera.SetOrthographicSize(state.orthographic_size);
    camera.SetClipPlanes(state.near_plane, state.far_plane);
    camera.OnUpdate(0.0f);
}

EditorCameraState CaptureEditorCameraState(const Engine::EditorCamera& camera) {
    EditorCameraState state{};
    state.struct_size = sizeof(EditorCameraState);
    state.state_revision = camera.GetStateRevision();
    state.projection = camera.GetProjectionType() ==
        Engine::CameraProjectionType::Orthographic ? 1 : 0;
    const auto position = camera.GetPosition();
    const auto focus = camera.GetFocusPoint();
    state.position_x = position.x;
    state.position_y = position.y;
    state.position_z = position.z;
    state.focus_x = focus.x;
    state.focus_y = focus.y;
    state.focus_z = focus.z;
    state.yaw = camera.GetYaw();
    state.pitch = camera.GetPitch();
    state.distance = camera.GetDistance();
    state.field_of_view = camera.GetFieldOfView();
    state.orthographic_size = camera.GetOrthographicSize();
    state.near_plane = camera.GetNearPlane();
    state.far_plane = camera.GetFarPlane();
    state.roll = camera.GetRoll();
    return state;
}
} // namespace

Engine::EditorCamera* EngineHost::ResolveSlotCamera(int32_t slot) {
    if (slot <= 1 || slot > ENGINE_HOST_VIEWPORT_SLOT_COUNT) return nullptr;
    const size_t index = static_cast<size_t>(slot - 1);
    if (!m_ViewportSlotCameras[index]) {
        auto camera = std::make_unique<Engine::EditorCamera>();
        camera->SetExternalInputMode(true);
        camera->SetViewportSize(1.0f, 1.0f);
        m_ViewportSlotCameras[index] = std::move(camera);
        m_ViewportSlotCameraDirty[index] = true;
    }
    Engine::EditorCamera* camera = m_ViewportSlotCameras[index].get();
    EditorCameraState pending{};
    bool applyPending = false;
    {
        std::lock_guard<std::mutex> lock(m_CameraStateMutex);
        if (m_ViewportSlotCameraDirty[index]) {
            if (m_ViewportCameraSlotSet[index]) {
                pending = m_ViewportCameraSlots[index];
                applyPending = true;
            } else if (m_LastCameraState.struct_size ==
                       sizeof(EditorCameraState)) {
                // Untouched slots start from the current framing so a newly
                // enabled quad view is not four identical arbitrary cameras.
                pending = m_LastCameraState;
                applyPending = true;
            }
            m_ViewportSlotCameraDirty[index] = false;
        }
    }
    if (applyPending) ApplyEditorCameraStateToCamera(*camera, pending);
    if (const auto* live = m_Application ? m_Application->GetProduction3DCamera()
                                        : nullptr) {
        if (!m_ViewportCameraSlotSet[index])
            camera->SetClipPlanes(live->GetNearPlane(), live->GetFarPlane());
    }
    return camera;
}

void EngineHost::RefreshSlotCameraStates() {
    std::lock_guard<std::mutex> lock(m_CameraStateMutex);
    for (size_t i = 1; i < ENGINE_HOST_VIEWPORT_SLOT_COUNT; ++i) {
        if (!m_ViewportSlotCameras[i]) continue;
        m_ViewportCameraSlots[i] =
            CaptureEditorCameraState(*m_ViewportSlotCameras[i]);
        m_ViewportCameraSlotSet[i] = true;
    }
}


void EngineHost::ApplyPendingEditorCameraState() {
    EditorCameraState state{};
    {
        std::lock_guard<std::mutex> lock(m_CameraStateMutex);
        if (!m_CameraStatePending || !m_Application) return;
        state = m_PendingCameraState;
    }
    auto* camera = m_Application->GetProduction3DCameraMutable();
    if (!camera) return;   // keep pending until 3D resources create the camera
    {
        std::lock_guard<std::mutex> lock(m_CameraStateMutex);
        if (!m_CameraStatePending) return;
        m_CameraStatePending = false;
    }
    camera->SetProjectionType(state.projection == 1
        ? Engine::CameraProjectionType::Orthographic
        : Engine::CameraProjectionType::Perspective);
    camera->SetFocusPoint(Engine::Vec3(state.focus_x, state.focus_y, state.focus_z));
    camera->SetYaw(state.yaw);
    camera->SetPitch(state.pitch);
    camera->SetRoll(state.roll);
    camera->SetDistance(state.distance);
    camera->SetFieldOfView(state.field_of_view);
    camera->SetOrthographicSize(state.orthographic_size);
    camera->SetClipPlanes(state.near_plane, state.far_plane);
    const float yawRadians = state.yaw * 3.14159265358979323846f / 180.0f;
    const float pitchRadians = state.pitch * 3.14159265358979323846f / 180.0f;
    const float forwardX = std::cos(pitchRadians) * std::cos(yawRadians);
    const float forwardY = std::sin(pitchRadians);
    const float forwardZ = std::cos(pitchRadians) * std::sin(yawRadians);
    state.position_x = state.focus_x - forwardX * state.distance;
    state.position_y = state.focus_y - forwardY * state.distance;
    state.position_z = state.focus_z - forwardZ * state.distance;
    state.state_revision = camera->GetStateRevision();
    std::lock_guard<std::mutex> lock(m_CameraStateMutex);
    m_LastCameraState = state;
    if (m_PendingCameraRequestSequence != 0) {
        m_ViewportRuntime.Complete(m_PendingCameraRequestSequence, 1,
                                   m_ViewportRuntime.SurfaceGeneration(),
                                   m_ViewportRuntime.SceneGeneration(),
                                   ViewportCompletionStatus::Completed);
        m_PendingCameraRequestSequence = 0;
    }
}

void EngineHost::ApplyPendingPresentationState() {
    if (!m_Application) return;

    int32_t viewMode = kViewModeUnset;
    float flySpeed = kFlySpeedUnset;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        viewMode = m_RequestedViewMode;
        flySpeed = m_RequestedFlySpeed;
    }

    if (viewMode != kViewModeUnset && viewMode != m_AppliedViewMode) {
        if (Engine::IsSupportedViewModeValue(viewMode)) {
            m_Application->SetProductionViewMode(
                static_cast<Engine::ViewMode>(viewMode));
            m_AppliedViewMode = viewMode;
        }
    }

    if (flySpeed != kFlySpeedUnset && flySpeed != m_AppliedFlySpeed) {
        auto* camera = m_Application->GetProduction3DCameraMutable();
        if (!camera) return;   // keep requested until the 3D camera exists
        if (std::isfinite(flySpeed) && flySpeed >= 0.05f && flySpeed <= 100.0f) {
            camera->SetFlySpeed(flySpeed);
            m_AppliedFlySpeed = flySpeed;
        }
    }
}

int32_t EngineHost::GetLastFrameResult(RuntimeResult* result) {
    if (!result) return -1;
    std::lock_guard<std::mutex> lock(m_Mutex);
    *result = m_LastFrameResult;
    return 0;
}

void EngineHost::ForwardEvent(int32_t type,
                              uint64_t generation,
                              const char* payload) {
    std::lock_guard<std::recursive_mutex> callbackLock(m_CallbackMutex);
    EngineHostEventCallback callback = nullptr;
    void* userData = nullptr;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        callback = m_EventCallback;
        userData = m_EventUserData;
    }
    if (callback) callback(type, generation, payload, userData);
}

int32_t EngineHost::SetEventCallback(EngineHostEventCallback callback,
                                      void* userData) {
    std::lock_guard<std::recursive_mutex> callbackLock(m_CallbackMutex);
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_EventCallback = callback;
    m_EventUserData = userData;
    return 0;
}

int32_t EngineHost::GetGraphicsState(int32_t* ready, int32_t* current) {
    if (!ready || !current) return -1;
    std::lock_guard<std::mutex> lifecycleLock(m_LifecycleMutex);
    *ready = m_GraphicsFactory &&
             m_GraphicsFactory->IsPersistentContextReady() ? 1 : 0;
    *current = m_GraphicsFactory &&
               m_GraphicsFactory->IsPersistentContextCurrent() ? 1 : 0;
    if (m_State.load() == ENGINE_HOST_STATE_FAULTED ||
        (m_GraphicsTeardownAttempted.load() &&
         !m_GraphicsTeardownSucceeded.load()) ||
        (m_EmergencyTeardownRequested.load() &&
         !m_EmergencyTeardownCompleted.load())) {
        return -1;
    }
    return 0;
}

int32_t EngineHost::GetGraphicsCounters(uint64_t* makeCurrent,
                                          uint64_t* uncurrent) {
    if (!makeCurrent || !uncurrent) return -1;
    std::lock_guard<std::mutex> lifecycleLock(m_LifecycleMutex);
    if (m_GraphicsFactory) {
        *makeCurrent = m_GraphicsFactory->GetMakeCurrentCount();
        *uncurrent = m_GraphicsFactory->GetUncurrentCount();
    } else {
        *makeCurrent = m_LastMakeCurrentCount.load();
        *uncurrent = m_LastUncurrentCount.load();
    }
    return 0;
}

int32_t EngineHost::GetGlobalProofState(
    int32_t* applicationPresent,
    int32_t* timeInitialized,
    int32_t* sceneInitialized,
    int32_t* jobSystemPresent,
    int32_t* resourceManagerPresent,
    int32_t* fileWatcherPresent) {
    if (!applicationPresent || !timeInitialized || !sceneInitialized ||
        !jobSystemPresent || !resourceManagerPresent ||
        !fileWatcherPresent) return -1;
    *applicationPresent = m_GlobalApplicationPresent.load() ? 1 : 0;
    *timeInitialized = m_GlobalTimeInitialized.load() ? 1 : 0;
    *sceneInitialized = m_GlobalSceneInitialized.load() ? 1 : 0;
    *jobSystemPresent = m_GlobalJobSystemPresent.load() ? 1 : 0;
    *resourceManagerPresent = m_GlobalResourceManagerPresent.load() ? 1 : 0;
    *fileWatcherPresent = m_GlobalFileWatcherPresent.load() ? 1 : 0;
    return 0;
}

int32_t EngineHost::GetSessionProofState(EditorSessionRuntimeStats* stats) {
    if (!stats) return -1;
    std::lock_guard<std::mutex> proofLock(m_SessionProofMutex);
    stats->struct_size = sizeof(*stats);
    stats->stop_count = m_SessionStopCount.load();
    stats->on_create_count = m_SessionOnCreateCount.load();
    stats->on_destroy_count = m_SessionOnDestroyCount.load();
    stats->gameplay_handle_count = m_SessionGameplayHandleCount.load();
    stats->playing = m_SessionPlaying.load();
    stats->runtime_scene_present = m_SessionRuntimeScenePresent.load();
    stats->script_valid = m_SessionScriptValid.load();
    stats->callback_attached = m_SessionCallbackAttached.load();
    stats->gameplay_scene_present = m_SessionGameplayScenePresent.load();
    stats->hud_dirty = m_SessionHudDirty.load();
    stats->session_present = m_SessionProofPresent.load();
    stats->allocator_present = m_SessionAllocatorPresent.load();
    return 0;
}

int32_t EngineHost::GetRuntimeProofState(
    int32_t* applicationReady,
    int32_t* fboReady,
    int32_t* sessionAttached,
    int32_t* readbackVerified,
    uint32_t* fboId,
    uint32_t* fboWidth,
    uint32_t* fboHeight,
    uint64_t* frameCount,
    uint64_t* tickCount) {
    if (!applicationReady || !fboReady || !sessionAttached ||
        !readbackVerified || !fboId || !fboWidth || !fboHeight ||
        !frameCount || !tickCount) return -1;
    std::lock_guard<std::mutex> lifecycleLock(m_LifecycleMutex);
    *applicationReady = m_ApplicationReady.load() ? 1 : 0;
    *fboReady = m_FboReady.load() ? 1 : 0;
    *sessionAttached = m_SessionAttached.load() ? 1 : 0;
    *readbackVerified = m_ReadbackVerified.load() ? 1 : 0;
    *fboId = m_FboId.load();
    *fboWidth = m_FboWidth.load();
    *fboHeight = m_FboHeight.load();
    *frameCount = m_FrameId;
    *tickCount = m_TickCount.load();
    return 0;
}

// ================================================================
// HRC-3 P1：presentation target 读回（**C++ 内部测试 seam，不是 C ABI 导出**）
//
// 为什么是白色盒：P1 阶段刻意不新增 C 导出（那是 P2 的 additive Fetch op）。
// 但 P1 的验收要求"像素确实不同于 clear-only 帧"，没有读回就无法取证，
// 因此这里提供仅供 native contract test 使用的内部读回。managed 侧通道留给 P2。
//
// 线程纪律与 P2-H4 同源：GL 访问只在 runtime 线程、context current 时发生。
// ================================================================
EditorSession* EngineHost::SessionForTesting() const { return m_Session.get(); }

float EngineHost::ProductionExposureForTesting() const {
    auto* renderer =
        m_Application ? m_Application->GetProduction3DMeshRenderer() : nullptr;
    return renderer ? renderer->GetExposure() : 1.0f;
}

void EngineHost::PollProjectEngineSettingsForTesting() {
    PollProjectEngineSettings();
}

void EngineHost::SetRuntimePauseForTesting(bool paused) {
    if (m_Application) {
        m_Application->GetPauseController().SetReason(
            Engine::PauseReason::Physics, paused);
    }
}

void EngineHost::SetTimeScaleForTesting(float scale) {
    Engine::Time::SetTimeScale(scale);
}

int32_t EngineHost::PresentationTargetWidth() const {
    return m_PresentationFbo ? static_cast<int32_t>(m_PresentationFbo->GetWidth()) : 0;
}

int32_t EngineHost::PresentationTargetHeight() const {
    return m_PresentationFbo ? static_cast<int32_t>(m_PresentationFbo->GetHeight()) : 0;
}

int32_t EngineHost::ReadPresentationPixels(std::vector<uint8_t>& out) {
    out.clear();
    if (!m_PresentationFbo || !m_GraphicsFactory || !m_RenderContext) return 0;
    const int32_t width = static_cast<int32_t>(m_PresentationFbo->GetWidth());
    const int32_t height = static_cast<int32_t>(m_PresentationFbo->GetHeight());
    if (width <= 0 || height <= 0) return 0;

    auto result = RuntimeResult{};
    const int32_t code = Submit(
        [this, width, height, &out]() -> int32_t {
            if (MakeRuntimeContextCurrent() != 0) return -1;
            auto& gl = m_GraphicsFactory->GetGLContext();
            m_PresentationFbo->Bind();
            gl.ReadBuffer(GL_COLOR_ATTACHMENT0);
            out.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u, 0u);
            gl.ReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
            m_PresentationFbo->Unbind();
            m_GraphicsFactory->UncurrentPersistentContext();
            return 0;
        },
        &result,
        ENGINE_HOST_STAGE_FBO);
    if (code != 0) {
        out.clear();
        return 0;
    }
    return static_cast<int32_t>(out.size());
}


int32_t EngineHost::ReadPresentationPickIdsForTest(std::vector<int32_t>& out) {
    out.clear();
    if (!m_PresentationFbo || !m_GraphicsFactory || !m_RenderContext) return 0;
    const int32_t width = static_cast<int32_t>(m_PresentationFbo->GetWidth());
    const int32_t height = static_cast<int32_t>(m_PresentationFbo->GetHeight());
    if (width <= 0 || height <= 0) return 0;
    auto result = RuntimeResult{};
    const int32_t code = Submit(
        [this, width, height, &out]() -> int32_t {
            if (MakeRuntimeContextCurrent() != 0) return -1;
            auto& gl = m_GraphicsFactory->GetGLContext();
            m_PresentationFbo->Bind();
            gl.ReadBuffer(GL_COLOR_ATTACHMENT1);
            out.assign(static_cast<size_t>(width) * static_cast<size_t>(height), 0);
            gl.ReadPixels(0, 0, width, height, GL_RED_INTEGER, GL_INT,
                          out.data());
            gl.ReadBuffer(GL_COLOR_ATTACHMENT0);
            m_PresentationFbo->Unbind();
            m_GraphicsFactory->UncurrentPersistentContext();
            return 0;
        },
        &result,
        ENGINE_HOST_STAGE_FBO);
    if (code != 0) {
        out.clear();
        return 0;
    }
    return static_cast<int32_t>(out.size());
}int32_t EngineHost::GetTeardownState(int32_t* emergencyRequested,
                                     int32_t* emergencyCompleted,
                                     int32_t* graphicsTeardownAttempted,
                                     int32_t* graphicsTeardownSucceeded,
                                     int32_t* lifecycleTimedOut) {
    if (!emergencyRequested || !emergencyCompleted ||
        !graphicsTeardownAttempted || !graphicsTeardownSucceeded ||
        !lifecycleTimedOut) return -1;
    *emergencyRequested = m_EmergencyTeardownRequested.load() ? 1 : 0;
    *emergencyCompleted = m_EmergencyTeardownCompleted.load() ? 1 : 0;
    *graphicsTeardownAttempted = m_GraphicsTeardownAttempted.load() ? 1 : 0;
    *graphicsTeardownSucceeded = m_GraphicsTeardownSucceeded.load() ? 1 : 0;
    *lifecycleTimedOut = m_LifecycleTimedOut.load() ? 1 : 0;
    return 0;
}

int32_t EngineHost::GetLastDiagnostic(char* out, int32_t cap) {
    if (cap < 0 || (!out && cap != 0)) return -1;
    std::lock_guard<std::mutex> lifecycleLock(m_LifecycleMutex);
    std::lock_guard<std::mutex> lock(m_Mutex);
    const int32_t length = static_cast<int32_t>(m_LastDiagnostic.size());
    if (cap == 0) return length;
    const int32_t copy = std::min(length, cap - 1);
    if (copy > 0) {
        std::memcpy(out, m_LastDiagnostic.data(), static_cast<size_t>(copy));
    }
    out[copy] = '\0';
    return length;
}

// ════════════════════════════════════════════════════════════
// A7 op-dispatch seam
//
// 不新增第二个 executor：所有 SESSION op 复用既有 Submit()，
// 因此仍只有 native runtime thread 一个执行者（A7-C03 / G1-06）。
// GL 依赖 op 走 pending-edit queue，只在 PumpOneFrame 已持有
// context 的窗口内执行（A7-C04 / G1-04），frame 边界仍
// graphicsCurrent == 0（A4 invariant / G1-05）。
// ════════════════════════════════════════════════════════════

bool EngineHost::IsKnownOp(int32_t op) noexcept {
    return op > ENGINE_HOST_OP_NONE && op < ENGINE_HOST_OP_COUNT;
}

bool EngineHost::RequiresGraphicsContext(int32_t op) noexcept {
    // HRC-3 P2：`GET_PRESENTATION_FRAME` 确实需要 GL context（读回在 runtime 线程内
    // make-current 后完成），因此这里**必须**正确标记为 true。
    // 注意：这会让 Dispatch 把它路由进 pending-edit 队列，所以 Dispatch 侧另有
    // IsFetchOnlyOp 显式拦截（见下），保证它只能经 EngineHost_Fetch 使用。
    return op == ENGINE_HOST_OP_ASSIGN_SPRITE ||
           op == ENGINE_HOST_OP_GET_PRESENTATION_FRAME ||
           // EC-ALIGN: projection instantiates textures/components and must run
           // inside the same current-context window as the frame that displays it.
           op == ENGINE_HOST_OP_APPLY_SCENE_PROJECTION ||
           // HRC-3 D3：pick 需要 GL context，且 readback 必须在 runtime 线程的
           // make-current 窗口内完成，因此路由进 pending-edit 队列。
           op == ENGINE_HOST_OP_PICK;
}

void EngineHost::ApplyTransformOverrides(Engine::Scene* scene) {
    if (!scene || m_TransformOverrides.empty() || !m_Session ||
        scene != m_Session->GetEditScene())
        return;
    // Index the edit scene once per frame; drag override sets are small.
    std::unordered_map<uint64_t, Engine::GameObject*> byId;
    byId.reserve(m_TransformOverrides.size() * 2);
    for (Engine::GameObject* obj : scene->GetAllEntities()) {
        if (obj) byId[obj->GetSceneEntityId()] = obj;
    }
    for (const auto& [entityId, trs] : m_TransformOverrides) {
        const auto it = byId.find(entityId);
        if (it == byId.end()) continue;
        auto& transform = it->second->GetTransform();
        transform.SetPosition(Engine::Vec3(trs[0], trs[1], trs[2]));
        transform.SetRotationEuler(Engine::Vec3(trs[3], trs[4], trs[5]));
        transform.SetScale(Engine::Vec3(trs[6], trs[7], trs[8]));
    }
}

void EngineHost::ApplyAnimationScrub(Engine::Scene* scene) {
    if (!scene || !m_AnimationScrubEnabled || !m_Session ||
        scene != m_Session->GetEditScene())
        return;
    for (Engine::GameObject* obj : scene->GetAllEntities()) {
        if (!obj) continue;
        if (auto* skin = obj->GetComponent<Engine::SkinningComponent>())
            skin->ScrubTo(m_AnimationScrubTime);
    }
}

float EngineHost::AdvanceTransportTime(float timeSeconds, float dtSeconds,
                                       float speed, float durationSeconds,
                                       bool loop, bool& playing) {
    if (!playing)
        return timeSeconds;
    if (durationSeconds <= 0.0f || !std::isfinite(durationSeconds)) {
        playing = false;
        return timeSeconds;
    }
    const float step =
        std::max(0.0f, dtSeconds) * std::max(0.0f, speed);
    float next = timeSeconds + step;
    if (next >= durationSeconds) {
        if (loop) {
            next = std::fmod(next, durationSeconds);
        } else {
            next = durationSeconds;
            playing = false;
        }
    }
    return next;
}

void EngineHost::AdvanceAnimationTransport(Engine::Scene* scene,
                                           float dtSeconds) {
    if (!m_AnimationTransportPlaying || !scene || !m_Session ||
        scene != m_Session->GetEditScene())
        return;
    const float duration = MaxEditSceneAnimationDuration(scene);
    bool playing = m_AnimationTransportPlaying;
    m_AnimationScrubTime = AdvanceTransportTime(
        m_AnimationScrubTime, dtSeconds, m_AnimationTransportSpeed,
        duration, m_AnimationTransportLoop, playing);
    m_AnimationTransportPlaying = playing;
}

float EngineHost::MaxEditSceneAnimationDuration(Engine::Scene* scene) {
    float duration = 0.0f;
    if (!scene) return duration;
    for (Engine::GameObject* obj : scene->GetAllEntities()) {
        if (!obj) continue;
        if (auto* skin = obj->GetComponent<Engine::SkinningComponent>()) {
            if (const auto& anim = skin->GetAnimation())
                duration = std::max(duration, anim->GetDuration());
        }
    }
    return duration;
}

bool EngineHost::IsFetchOnlyOp(int32_t op) noexcept {
    // HRC-3 P2：presentation frame 只能通过 EngineHost_Fetch 取。
    // HRC-3 D3：`PICK` 的**结果读取**同样只能经 EngineHost_Fetch。
    // 这里**不**把 PICK 列为 fetch-only：同一个 op 值在 Dispatch 上表示
    // "提交请求"（RequiresGraphicsContext → pending edit），在 Fetch 上才表示
    // "取回结果"。两个入口语义分离，结果读取因此无法误走普通 Dispatch 执行路径。
    return op == ENGINE_HOST_OP_GET_PRESENTATION_FRAME ||
           op == ENGINE_HOST_OP_FETCH_VIEWPORT_REGION_PICK_RESULT ||
           // UI-EC EC-05 (v1.26): readback-only presentation values.
           op == ENGINE_HOST_OP_GET_VIEW_MODE ||
           op == ENGINE_HOST_OP_GET_DRAW_CALLS ||
           op == ENGINE_HOST_OP_GET_FLY_SPEED ||
           op == ENGINE_HOST_OP_GET_RENDER_FRAME_METADATA ||
           op == ENGINE_HOST_OP_GET_RENDER_STATS ||
           op == ENGINE_HOST_OP_GET_ENVIRONMENT_STATE ||
           op == ENGINE_HOST_OP_GET_SCENE_PROJECTION_STATE ||
           op == ENGINE_HOST_OP_GET_GAME_VIEW_FRAME ||
           op == ENGINE_HOST_OP_GET_RUNTIME_GAME_CAMERA ||
           op == ENGINE_HOST_OP_GET_TRANSPORT_STATE ||
           op == ENGINE_HOST_OP_GET_PRESENTATION_SURFACE_STATE ||
           op == ENGINE_HOST_OP_GET_PRESENTATION_SHARED_TEXTURE ||
           // v1.47: the bone-name read is a pure scene query.
           op == ENGINE_HOST_OP_GET_SKINNING_BONES ||
            // v1.49: the preview render only ever leaves through Fetch.
            op == ENGINE_HOST_OP_GET_MATERIAL_PREVIEW ||
            // v1.50: probe state is a pure query.
            op == ENGINE_HOST_OP_GET_LIGHT_PROBE_STATE ||
            // v1.51: navmesh path/state reads are pure queries.
            op == ENGINE_HOST_OP_GET_NAVMESH_PATH ||
            op == ENGINE_HOST_OP_GET_NAVMESH_STATE ||
            // v1.52: script results only ever leave through Fetch.
            op == ENGINE_HOST_OP_GET_EDITOR_SCRIPT_RESULT ||
            // v1.53: shadow state is a pure query.
            op == ENGINE_HOST_OP_GET_SHADOW_STATE ||
            // v1.55: the capability mask only ever leaves through Fetch.
            op == ENGINE_HOST_OP_GET_OP_CAPABILITIES ||
            // v1.56: scrub state is a pure query.
            op == ENGINE_HOST_OP_GET_ANIMATION_SCRUB_STATE ||
            // v1.58: transport state is a pure query.
            op == ENGINE_HOST_OP_GET_ANIMATION_TRANSPORT_STATE ||
            // v1.59: clip list is a pure query.
            op == ENGINE_HOST_OP_GET_ANIMATION_CLIPS;
}

int32_t EngineHost::MinFetchCapacityForOp(int32_t op) noexcept {
    switch (op) {
    case ENGINE_HOST_OP_FETCH_VIEWPORT_REGION_PICK_RESULT:
        // Header-only minimum; callers may supply a larger buffer and retry
        // after observing total_count without consuming the result.
        return ENGINE_HOST_REGION_PICK_HEADER_BYTES;
    case ENGINE_HOST_OP_PICK:
        // HRC-3 D3：定长 32B —— 只搬一个像素的 readback，ID 表面不跨 ABI。
        return ENGINE_HOST_PICK_RESULT_PACKET_BYTES;
    case ENGINE_HOST_OP_GET_PRESENTATION_FRAME:
        // P1.3：外层只校验最小容量（header），实际 required 由
        // FetchPresentationFrame 按运行时 FBO 尺寸计算。这样非默认尺寸的
        // 帧不会在进入 runtime 线程之前就被拒绝。
        return ENGINE_HOST_FRAME_PACKET_HEADER_BYTES;
    case ENGINE_HOST_OP_GET_GAME_VIEW_FRAME:
        return ENGINE_HOST_FRAME_PACKET_BYTES;
    case ENGINE_HOST_OP_GET_RUNTIME_GAME_CAMERA:
        return static_cast<int32_t>(sizeof(RuntimeGameCameraStateV1));
    case ENGINE_HOST_OP_GET_TRANSPORT_STATE:
        return static_cast<int32_t>(sizeof(TransportStateV1));
    case ENGINE_HOST_OP_GET_PRESENTATION_SURFACE_STATE:
        return static_cast<int32_t>(sizeof(PresentationSurfaceStateV1));
    case ENGINE_HOST_OP_GET_PRESENTATION_SHARED_TEXTURE:
        return static_cast<int32_t>(sizeof(PresentationSharedTextureV1));
    case ENGINE_HOST_OP_GET_ENTITY_NAME:
    case ENGINE_HOST_OP_GET_ASSET_PATH:
    case ENGINE_HOST_OP_GET_ASSET_GUID:
    case ENGINE_HOST_OP_GET_ENTITY_SPRITE:
    case ENGINE_HOST_OP_GET_ENTITY_SCRIPT:
    case ENGINE_HOST_OP_SCRIPT_READ:
    case ENGINE_HOST_OP_GET_WARNINGS:
        return 4096;
    case ENGINE_HOST_OP_GET_COMPONENT_PROPERTY:
    // F2 B6: the By-Id read surface is Fetch-only and shares the same bound as
    // the index-based property read. Without these two registrations
    // `Fetch` rejects them as "unknown or non-fetch editor op" before the
    // capacity comparison is ever reached, so the inspector can never learn
    // that an entity carries a Mesh component.
    case ENGINE_HOST_OP_GET_COMPONENT_TYPE_AT_BY_ID:
    case ENGINE_HOST_OP_GET_COMPONENT_PROPERTY_BY_ID:
        return 512;
    case ENGINE_HOST_OP_GET_MATERIAL_JSON:
    case ENGINE_HOST_OP_GET_ASSET_DEPENDENCIES:
    case ENGINE_HOST_OP_GET_PREFAB_RECONCILIATION_STATUS:
    case ENGINE_HOST_OP_PREVIEW_PREFAB_RECONCILIATION:
    // v1.47: the joined bone-name list stays bounded by the same 64 KiB cap.
    case ENGINE_HOST_OP_GET_SKINNING_BONES:
        return 65536;
    case ENGINE_HOST_OP_GET_ENTITY_POSITION:
        return static_cast<int32_t>(sizeof(float) * 3);
    case ENGINE_HOST_OP_GET_ENTITY_TRANSFORM:
        return static_cast<int32_t>(sizeof(float) * 9);
    case ENGINE_HOST_OP_GET_ENTITY_SCENE_ID:
    case ENGINE_HOST_OP_GET_LAST_DUPLICATED_ENTITY_ID:
    case ENGINE_HOST_OP_GET_LAST_INSTANTIATED_ENTITY_ID:
        return static_cast<int32_t>(sizeof(uint64_t));
    case ENGINE_HOST_OP_GET_ENTITY_PARENT_ID:
    case ENGINE_HOST_OP_GET_ENTITY_CHILD_ID:
        return static_cast<int32_t>(sizeof(uint64_t));
    case ENGINE_HOST_OP_GET_ENTITY_NAME_BY_ID:
    case ENGINE_HOST_OP_GET_PREFAB_INSTANCE_JSON:
        return 4096;
    case ENGINE_HOST_OP_GET_ENTITY_TRANSFORM_BY_ID:
        return static_cast<int32_t>(sizeof(float) * 9);
    case ENGINE_HOST_OP_GET_EDITOR_VIEW_PROJECTION:
        return static_cast<int32_t>(sizeof(float) * 16);
    case ENGINE_HOST_OP_GET_VIEW_MODE:
    case ENGINE_HOST_OP_GET_DRAW_CALLS:
    case ENGINE_HOST_OP_GET_FLY_SPEED:
        return static_cast<int32_t>(sizeof(int32_t));
    case ENGINE_HOST_OP_GET_RENDER_FRAME_METADATA:
        return static_cast<int32_t>(sizeof(RenderFrameMetadataV1));
    case ENGINE_HOST_OP_GET_RENDER_STATS:
        return static_cast<int32_t>(sizeof(RenderStatsV1));
    case ENGINE_HOST_OP_GET_ENVIRONMENT_STATE:
        return static_cast<int32_t>(sizeof(EnvironmentStateV1));
    case ENGINE_HOST_OP_GET_MATERIAL_PREVIEW:
        return ENGINE_HOST_MATERIAL_PREVIEW_PACKET_BYTES;
    case ENGINE_HOST_OP_GET_LIGHT_PROBE_STATE:
        return static_cast<int32_t>(sizeof(LightProbeStateV1));
    case ENGINE_HOST_OP_GET_NAVMESH_PATH:
        // Header (count+reserved) plus at most 4096 waypoints.
        return 8 + 4096 * 12;
    case ENGINE_HOST_OP_GET_NAVMESH_STATE:
        return static_cast<int32_t>(sizeof(NavMeshStateV1));
    case ENGINE_HOST_OP_GET_EDITOR_SCRIPT_RESULT:
        // Legacy full fetch still requires capacity >= payload; chunked fetch
        // (strArg != nullptr, arg0 = byte offset) accepts any non-empty chunk.
        return 1;
    case ENGINE_HOST_OP_GET_SHADOW_STATE:
        return static_cast<int32_t>(sizeof(ShadowStateV1));
    case ENGINE_HOST_OP_GET_OP_CAPABILITIES:
        return static_cast<int32_t>(sizeof(OpCapabilitiesV1));
    case ENGINE_HOST_OP_GET_ANIMATION_SCRUB_STATE:
        return static_cast<int32_t>(sizeof(AnimationScrubStateV1));
    case ENGINE_HOST_OP_GET_ANIMATION_TRANSPORT_STATE:
        return static_cast<int32_t>(sizeof(AnimationTransportStateV1));
    case ENGINE_HOST_OP_GET_ANIMATION_CLIPS:
        // Header + at most 64 entries (see the fetch handler).
        return static_cast<int32_t>(sizeof(AnimationClipsHeaderV1) +
                                   64 * sizeof(AnimationClipEntryV1));
    case ENGINE_HOST_OP_GET_SCENE_PROJECTION_STATE:
        return static_cast<int32_t>(sizeof(SceneProjectionStateV1));
    default:
        return 0;
    }
}

EditorSession* EngineHost::RequireSessionForEdit(RuntimeResult* result) noexcept {
    if (m_Session) return m_Session.get();
    RecordEditFailure("editor session is not attached; open a project first");
    if (result) {
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_INVALID_STATE,
                           ENGINE_HOST_STAGE_EDIT,
                           "editor session is not attached; open a project first");
    }
    return nullptr;
}

void EngineHost::RecordEditFailure(const std::string& diagnostic) {
    SetDiagnostic(diagnostic.c_str());
}

namespace {

// Shared mesh-edit payload resolution: {"entity":<sceneId>, ...} ->
// edit-scene object + its runtime mesh. Returns false with `error` set.
bool ResolveMeshEditTarget(Engine::Scene* scene,
                           const nlohmann::json& payload,
                           Engine::GameObject** objectOut,
                           std::shared_ptr<Engine::Mesh>* meshOut,
                           std::string* error) {
    if (!payload.is_object() || !payload.contains("entity") ||
        !payload["entity"].is_number_unsigned()) {
        *error = "malformed payload (entity missing)";
        return false;
    }
    if (!scene) {
        *error = "no edit scene";
        return false;
    }
    auto* object = FindSceneObjectById(
        *scene, payload["entity"].get<uint64_t>());
    if (!object) {
        *error = "entity not found";
        return false;
    }
    auto* meshComp = object->GetComponent<Engine::MeshComponent>();
    auto mesh = meshComp ? meshComp->GetMesh() : nullptr;
    if (!mesh) {
        *error = "entity has no mesh";
        return false;
    }
    *objectOut = object;
    *meshOut = std::move(mesh);
    return true;
}

// Topology edits collapse asset spans to one (indices are rebuilt
// contiguously); the first span's material slot survives.
void CollapseAssetSpans(Engine::AssetImport::MeshAsset& asset) {
    if (asset.primitives.empty())
        return;
    Engine::AssetImport::MeshAssetSpan single;
    single.firstIndex = 0;
    single.indexCount = static_cast<uint32_t>(asset.indices.size());
    single.materialIndex = asset.primitives[0].materialIndex;
    single.nodeName = asset.primitives[0].nodeName;
    for (int i = 0; i < 16; ++i)
        single.sourceTransform[i] = asset.primitives[0].sourceTransform[i];
    asset.primitives = {single};
}

} // namespace

int32_t EngineHost::ExecuteSessionOp(int32_t op,
                                     int32_t arg0,
                                     int32_t arg1,
                                     const char* strArg,
                                     const char* strArg2,
                                     const char* strArg3,
                                     const float* floatArg,
                                     RuntimeResult* result) {
    constexpr size_t kMaxEditorScriptResultBytes =
        4ull * 1024ull * 1024ull;
    const std::string text = strArg ? strArg : "";

    auto fail = [&](const char* fallback) {
        const std::string& last = m_Session ? m_Session->GetLastError()
                                            : std::string();
        const std::string diagnostic = last.empty() ? std::string(fallback) : last;
        RecordEditFailure(diagnostic);
        if (result) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_SESSION_FAILED,
                               ENGINE_HOST_STAGE_EDIT,
                               diagnostic.c_str());
        }
        return -1;
    };

    // UI-EC EC-05 (ABI v1.26): presentation state is not scene state, so it
    // rejects independently of the session error channel and never claims to
    // have changed the document.
    auto failPresentation = [&](const char* diagnostic) {
        RecordEditFailure(diagnostic);
        if (result) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_INVALID_STATE,
                               ENGINE_HOST_STAGE_EDIT,
                               diagnostic);
        }
        return -1;
    };

    switch (op) {
    case ENGINE_HOST_OP_SET_PRESENTATION_SURFACE: {
        uint64_t hwnd = 0;
        if (!ParseU64(strArg, &hwnd)) {
            return failPresentation("set presentation surface: invalid HWND");
        }
        uint32_t width = 0, height = 0;
        if (floatArg && std::isfinite(floatArg[0]) && std::isfinite(floatArg[1])
            && floatArg[0] > 0.0f && floatArg[1] > 0.0f) {
            width = static_cast<uint32_t>(std::lround(floatArg[0]));
            height = static_cast<uint32_t>(std::lround(floatArg[1]));
        }
        return ConfigurePresentationSurface(arg0, hwnd, width, height, result);
    }
    case ENGINE_HOST_OP_SET_GAME_VIEW: {
        const bool enabled = arg0 != 0;
        uint32_t width = 480, height = 270;
        if (enabled) {
            if (!floatArg || !std::isfinite(floatArg[0]) ||
                !std::isfinite(floatArg[1]) || floatArg[0] <= 0.0f ||
                floatArg[1] <= 0.0f)
                return failPresentation(
                    "set game view: enabling requires positive width/height");
            const long w = std::lround(floatArg[0]);
            const long h = std::lround(floatArg[1]);
            if (w <= 0 || h <= 0 ||
                w > ENGINE_HOST_PRESENTATION_MAX_WIDTH ||
                h > ENGINE_HOST_PRESENTATION_MAX_HEIGHT)
                return failPresentation(
                    "set game view: dimensions are outside the supported range");
            width = static_cast<uint32_t>(w);
            height = static_cast<uint32_t>(h);
        }
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_GameViewEnabled.store(enabled);
            m_GameViewWidth = width;
            m_GameViewHeight = height;
        }
        return 0;
    }
    case ENGINE_HOST_OP_SET_VIEW_MODE: {
        if (!Engine::IsSupportedViewModeValue(arg0))
            return failPresentation(
                "set view mode: the production renderer cannot produce this mode");
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_RequestedViewMode = arg0;
        return 0;
    }
    case ENGINE_HOST_OP_SET_FLY_SPEED: {
        if (!floatArg)
            return failPresentation("set fly speed: missing value");
        const float speed = floatArg[0];
        if (!std::isfinite(speed) || speed < 0.05f || speed > 100.0f)
            return failPresentation(
                "set fly speed: value must be finite and within [0.05, 100]");
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_RequestedFlySpeed = speed;
        return 0;
    }

    case ENGINE_HOST_OP_CREATE_ENTITY: {
        const int32_t index = m_Session->CreateEntity(strArg);
        if (index < 0) return fail("create entity failed");
        return index;
    }
    case ENGINE_HOST_OP_DELETE_ENTITY:
        return m_Session->DeleteEntity(arg0) ? 0 : fail("delete entity failed");
    case ENGINE_HOST_OP_RENAME_ENTITY:
        return m_Session->RenameEntity(arg0, text) ? 0
                                                   : fail("rename entity failed");
    case ENGINE_HOST_OP_SET_ENTITY_POSITION: {
        if (!floatArg) return fail("set entity position: missing position");
        return m_Session->SetEntityPosition(arg0, floatArg) ? 0
                                                            : fail("set entity position failed");
    }
    case ENGINE_HOST_OP_GET_ENTITY_COUNT:
        return m_Session->GetEntityCount();
    case ENGINE_HOST_OP_GET_ASSET_COUNT:
        return m_Session->GetAssetCount();
    case ENGINE_HOST_OP_GET_ASSET_TYPE:
        return m_Session->GetAssetType(arg0);
    case ENGINE_HOST_OP_GET_ASSET_STATUS:
        return m_Session->GetAssetStatus(arg0);
    case ENGINE_HOST_OP_UPDATE_MATERIAL:
        return m_Session->UpdateMaterial(arg0, text)
            ? 0
            : fail("update material failed");
    case ENGINE_HOST_OP_REIMPORT_ASSET: {
        const int32_t index = m_Session->ReimportAsset(arg0, arg1 != 0);
        if (index < 0) return fail("reimport asset failed");
        return index;
    }
    case ENGINE_HOST_OP_SET_ENTITY_TRANSFORM: {
        if (!floatArg) return fail("set entity transform: missing values");
        return m_Session->SetEntityTransform(arg0, floatArg,
                                         floatArg + 3, floatArg + 6)
            ? 0 : fail("set entity transform failed");
    }
    case ENGINE_HOST_OP_UNDO_SCENE:
        return m_Session->UndoSceneEdit() ? 0 : fail("undo scene failed");
    case ENGINE_HOST_OP_REDO_SCENE:
        return m_Session->RedoSceneEdit() ? 0 : fail("redo scene failed");
    case ENGINE_HOST_OP_CAN_UNDO_SCENE:
        return m_Session->CanUndoSceneEdit() ? 1 : 0;
    case ENGINE_HOST_OP_CAN_REDO_SCENE:
        return m_Session->CanRedoSceneEdit() ? 1 : 0;
    case ENGINE_HOST_OP_BEGIN_SCENE_EDIT:
        return m_Session->BeginSceneEdit(text) ? 0 : fail("begin scene edit failed");
    case ENGINE_HOST_OP_COMMIT_SCENE_EDIT:
        return m_Session->CommitSceneEdit() ? 0 : fail("commit scene edit failed");
    case ENGINE_HOST_OP_CANCEL_SCENE_EDIT:
        return m_Session->CancelSceneEdit() ? 0 : fail("cancel scene edit failed");
    case ENGINE_HOST_OP_IMPORT_ASSET: {
        const int32_t index = m_Session->ImportAsset(text, arg0);
        if (index < 0) return fail("import asset failed");
        return index;
    }
    case ENGINE_HOST_OP_RENAME_ASSET:
        return m_Session->RenameAsset(arg0, text) ? 0 : fail("rename asset failed");
    case ENGINE_HOST_OP_ASSIGN_SCRIPT:
        return m_Session->AssignScript(arg0, arg1) ? 0
                                                   : fail("assign script failed");
    case ENGINE_HOST_OP_SCRIPT_SAVE:
        return m_Session->ScriptSave(arg0, text) ? 0 : fail("script save failed");
    case ENGINE_HOST_OP_SAVE_PROJECT:
        return m_Session->SaveProject() ? 0 : fail("save project failed");
    case ENGINE_HOST_OP_ADD_COMPONENT:
        return m_Session->AddComponent(arg0, text) ? 0
                                                   : fail("add component failed");
    case ENGINE_HOST_OP_REMOVE_COMPONENT:
        return m_Session->RemoveComponent(arg0, text) ? 0
                                                      : fail("remove component failed");
    case ENGINE_HOST_OP_HAS_COMPONENT:
        return m_Session->HasComponent(arg0, text) ? 1 : 0;
    case ENGINE_HOST_OP_SET_COMPONENT_PROPERTY:
        return m_Session->SetComponentProperty(arg0,
                                               text,
                                               strArg2 ? strArg2 : "",
                                               strArg3 ? strArg3 : "")
            ? 0
            : fail("set component property failed");
    case ENGINE_HOST_OP_IS_DIRTY:
        return m_Session->IsDirty() ? 1 : 0;
    case ENGINE_HOST_OP_GET_TOTAL_ENTITY_COUNT:
        return m_Session->GetTotalEntityCount();
    case ENGINE_HOST_OP_GET_ENTITY_CHILD_COUNT: {
        uint64_t id = 0;
        if (!ParseU64(text.c_str(), &id)) return fail("invalid entity id argument");
        return m_Session->GetEntityChildCount(id);
    }
    case ENGINE_HOST_OP_SET_ENTITY_TRANSFORM_BY_ID: {
        if (!floatArg) return fail("set entity transform: missing values");
        uint64_t id = 0;
        if (!ParseU64(text.c_str(), &id)) return fail("invalid entity id argument");
        return m_Session->SetEntityTransformById(id, floatArg,
                                                floatArg + 3, floatArg + 6)
            ? 0 : fail("set entity transform by id failed");
    }
    case ENGINE_HOST_OP_SET_ENTITY_PARENT: {
        uint64_t child = 0;
        uint64_t parent = 0;
        int32_t mode = 0;
        if (!ParseParentRequest(text.c_str(), &child, &parent, &mode))
            return fail("invalid parent request");
        return m_Session->SetEntityParent(child, parent, mode)
            ? 0 : fail("set entity parent failed");
    }
    case ENGINE_HOST_OP_DELETE_ENTITY_BY_ID: {
        uint64_t id = 0;
        if (!ParseU64(text.c_str(), &id)) return fail("invalid entity id argument");
        return m_Session->DeleteEntityById(id) ? 0 : fail("delete entity by id failed");
    }
    case ENGINE_HOST_OP_RENAME_ENTITY_BY_ID: {
        uint64_t id = 0;
        if (!ParseU64(text.c_str(), &id)) return fail("invalid entity id argument");
        return m_Session->RenameEntityById(id, strArg2 ? strArg2 : "")
            ? 0 : fail("rename entity by id failed");
    }
    case ENGINE_HOST_OP_DUPLICATE_ENTITY: {
        uint64_t id = 0;
        if (!ParseU64(text.c_str(), &id)) return fail("invalid entity id argument");
        uint64_t created = 0;
        if (!m_Session->DuplicateEntityById(id, arg0 != 0, &created))
            return fail("duplicate entity failed");
        m_LastDuplicatedEntityId.store(created);
        return 0;
    }
    case ENGINE_HOST_OP_CREATE_PREFAB_FROM_ENTITY: {
        uint64_t id = 0;
        if (!ParseU64(text.c_str(), &id)) return fail("invalid entity id argument");
        const int32_t idx = m_Session->CreatePrefabFromEntity(
            id, strArg2 ? strArg2 : "");
        if (idx < 0) return fail("create prefab failed");
        return idx;
    }

    case ENGINE_HOST_OP_INSTANTIATE_PREFAB: {
        uint64_t parent = 0;
        if (!text.empty() && !ParseU64(text.c_str(), &parent))
            return fail("invalid parent entity id argument");
        uint64_t root = 0;
        if (!m_Session->InstantiatePrefab(arg0, parent, &root))
            return fail("instantiate prefab failed");
        m_LastInstantiatedEntityId.store(root);
        return 0;
    }

    case ENGINE_HOST_OP_REVERT_OVERRIDE: {
        uint64_t root = 0;
        uint64_t local = 0;
        std::string component;
        std::string field;
        if (!ParseRevertRequest(text.c_str(), &root, &local, &component,
                                &field)) return fail("invalid revert request");
        if (component == "*")
            return m_Session->RevertPrefabInstance(root)
                ? 0 : fail("revert prefab instance failed");
        return m_Session->RevertPrefabOverride(root, local, component, field)
            ? 0 : fail("revert override failed");
    }

    case ENGINE_HOST_OP_APPLY_PREFAB_OVERRIDES: {
        uint64_t root = 0;
        if (!ParseU64(text.c_str(), &root)) return fail("invalid entity id argument");
        return m_Session->ApplyPrefabOverrides(root)
            ? 0 : fail("apply prefab overrides failed");
    }

    case ENGINE_HOST_OP_APPLY_PREFAB_RECONCILIATION: {
        uint64_t root = 0;
        if (!ParseU64(text.c_str(), &root)) return fail("invalid entity id argument");
        return m_Session->ExecutePrefabReconciliation(root)
            ? 0 : fail("apply prefab reconciliation failed");
    }

    case ENGINE_HOST_OP_GET_COMPONENT_COUNT_BY_ID: {
        uint64_t id = 0;
        if (!ParseU64(text.c_str(), &id)) return fail("invalid entity id argument");
        const int32_t count = m_Session->GetComponentCountById(id);
        return count < 0 ? fail("get component count by id failed") : count;
    }
    case ENGINE_HOST_OP_SET_COMPONENT_PROPERTY_BY_ID: {
        const size_t first = text.find(';');
        const size_t second = first == std::string::npos
            ? std::string::npos : text.find(';', first + 1);
        if (first == std::string::npos || second == std::string::npos)
            return fail("invalid component property request");
        uint64_t id = 0;
        if (!ParseU64(text.substr(0, first).c_str(), &id))
            return fail("invalid entity id argument");
        const std::string type = text.substr(first + 1, second - first - 1);
        const std::string prop = text.substr(second + 1);
        return m_Session->SetComponentPropertyById(id, type, prop,
                                                   strArg2 ? strArg2 : "")
            ? 0 : fail("set component property by id failed");
    }
    case ENGINE_HOST_OP_MOVE_ENTITY_SIBLING: {
        const size_t split = text.find(';');
        if (split == std::string::npos)
            return fail("invalid sibling move request");
        uint64_t id = 0;
        int32_t index = 0;
        if (!ParseU64(text.substr(0, split).c_str(), &id) ||
            !ParseI32(text.substr(split + 1).c_str(), &index))
            return fail("invalid sibling move request");
        return m_Session->MoveEntitySibling(id, index)
            ? 0 : fail("move entity sibling failed");
    }
    case ENGINE_HOST_OP_RESOLVE_RECONCILIATION_CONFLICT: {
        const size_t first = text.find(';');
        const size_t second = first == std::string::npos
            ? std::string::npos
            : text.find(';', first + 1);
        if (first == std::string::npos || second == std::string::npos)
            return fail("invalid reconciliation resolve request");
        const std::string rootText = text.substr(0, first);
        const std::string conflictId = text.substr(first + 1,
                                                    second - first - 1);
        const std::string action = text.substr(second + 1);
        uint64_t root = 0;
        if (!ParseU64(rootText.c_str(), &root))
            return fail("invalid entity id argument");
        if (conflictId.empty())
            return fail("reconciliation conflict id is empty");
        if (action != "take_source" && action != "keep_local" &&
            action != "manual_edit")
            return fail("invalid reconciliation action");
        nlohmann::json value = nullptr;
        const std::string valueText = strArg2 ? strArg2 : "";
        if (!valueText.empty()) {
            try {
                value = nlohmann::json::parse(valueText);
            } catch (const std::exception&) {
                return fail("invalid reconciliation value JSON");
            }
        }
        return m_Session->ResolvePrefabReconciliationConflict(
            root, conflictId, action, value)
            ? 0 : fail("resolve reconciliation conflict failed");
    }
    case ENGINE_HOST_OP_SET_VIEWPORT_GRID: {
        if (!floatArg) return fail("set viewport grid: missing values");
        if (!m_Application) return fail("set viewport grid: runtime unavailable");
        m_Application->SetProductionGridConfig(
            floatArg[0] != 0.0f, floatArg[1], floatArg[2], arg0);
        return 0;
    }
    case ENGINE_HOST_OP_SET_VIEWPORT_OVERLAYS: {
        if (!m_Application)
            return fail("set viewport overlays: runtime unavailable");
        float opacity = 1.0f;
        float tintR = 1.0f;
        float tintG = 1.0f;
        float tintB = 1.0f;
        float markerScale = 1.0f;
        float lineWidth = 1.0f;
        if (floatArg) {
            // v1.37 additive style payload. Older callers pass null and keep
            // the historical fully opaque, untinted, unit-scale overlay.
            opacity = floatArg[0];
            tintR = floatArg[1];
            tintG = floatArg[2];
            tintB = floatArg[3];
            markerScale = floatArg[4];
            // v1.39: the extra float is read only when the caller explicitly
            // marks the payload as extended, so a v1.37/v1.38 caller that
            // still passes a five-element array can never be read past its end.
            if (arg1 == ENGINE_HOST_OVERLAY_ARG_STYLE_EXTENDED) {
                lineWidth = floatArg[5];
            }
        }
        m_Application->SetProductionOverlayStyle(
            opacity, tintR, tintG, tintB, markerScale, lineWidth);
        m_Application->SetProductionOverlays(
            static_cast<uint32_t>(arg0 < 0 ? 0 : arg0));
        return 0;
    }
    case ENGINE_HOST_OP_SET_VIEWPORT_SSAO: {
        if (!m_Application)
            return fail("set viewport ssao: runtime unavailable");
        if (arg0 != 0 && arg0 != 1)
            return fail("set viewport ssao: enabled flag must be 0 or 1");
        float strength = 1.0f;
        if (floatArg) {
            if (!std::isfinite(floatArg[0]))
                return fail("set viewport ssao: strength must be finite");
            strength = floatArg[0];
        }
        if (strength < 0.0f || strength > 1.0f)
            return fail("set viewport ssao: strength outside [0,1]");
        m_Application->SetProductionSSAO(arg0 != 0, strength);
        return 0;
    }
    case ENGINE_HOST_OP_SET_ENVIRONMENT_ENABLED: {
        if (!m_Application)
            return fail("set environment enabled: runtime unavailable");
        if (arg0 != 0 && arg0 != 1)
            return fail("set environment enabled: flag must be 0 or 1");
        // Enabling never manufactures a bake; a host without a valid IBL keeps
        // its ambient fallback and reports active=0 from GET_ENVIRONMENT_STATE.
        m_Application->SetProductionIBLEnabled(arg0 != 0);
        return 0;
    }
    case ENGINE_HOST_OP_SET_SHADOW_ENABLED: {
        if (!m_Application)
            return fail("set shadow enabled: runtime unavailable");
        if (arg0 != 0 && arg0 != 1)
            return fail("set shadow enabled: flag must be 0 or 1");
        // Enabling never manufactures a mapper; a host without a valid GL
        // depth mapper reports valid=0 from GET_SHADOW_STATE and keeps the
        // unshadowed lighting.
        m_Application->SetProductionShadowEnabled(arg0 != 0);
        return 0;
    }
    case ENGINE_HOST_OP_SET_TRANSFORM_OVERRIDE: {
        // strArg = decimal native scene entity id; floatArg = local TRS
        // (position xyz, euler degrees xyz, scale xyz), all finite.
        if (!strArg || *strArg == '\0')
            return fail("set transform override: entity id must not be empty");
        uint64_t entityId = 0;
        {
            const char* p = strArg;
            uint64_t value = 0;
            bool any = false;
            for (; *p >= '0' && *p <= '9'; ++p) {
                any = true;
                const uint64_t digit = static_cast<uint64_t>(*p - '0');
                if (value > (UINT64_MAX - digit) / 10)
                    return fail("set transform override: entity id overflow");
                value = value * 10 + digit;
            }
            if (!any || *p != '\0' || value == 0)
                return fail("set transform override: invalid entity id");
            entityId = value;
        }
        if (!floatArg)
            return fail("set transform override: transform values missing");
        std::array<float, 9> trs{};
        for (size_t i = 0; i < trs.size(); ++i) {
            if (!std::isfinite(floatArg[i]))
                return fail("set transform override: values must be finite");
            trs[i] = floatArg[i];
        }
        m_TransformOverrides[entityId] = trs;
        return 0;
    }
    case ENGINE_HOST_OP_CLEAR_TRANSFORM_OVERRIDES: {
        m_TransformOverrides.clear();
        return 0;
    }
    case ENGINE_HOST_OP_SET_ANIMATION_SCRUB: {
        if (arg0 != 0 && arg0 != 1)
            return fail("set animation scrub: flag must be 0 or 1");
        if (arg0 == 1) {
            if (!floatArg || !std::isfinite(floatArg[0]) || floatArg[0] < 0.0f)
                return fail("set animation scrub: time must be finite and >= 0");
            m_AnimationScrubTime = floatArg[0];
        }
        m_AnimationScrubEnabled = arg0 != 0;
        if (!m_AnimationScrubEnabled)
            m_AnimationTransportPlaying = false;
        return 0;
    }
    case ENGINE_HOST_OP_SET_ANIMATION_TRANSPORT: {
        if ((arg0 != 0 && arg0 != 1) || (arg1 != 0 && arg1 != 1))
            return fail("set animation transport: flags must be 0 or 1");
        if (!floatArg || !std::isfinite(floatArg[0]) || floatArg[0] <= 0.0f ||
            floatArg[0] > 10.0f)
            return fail("set animation transport: speed outside (0, 10]");
        m_AnimationTransportPlaying = arg0 != 0;
        m_AnimationTransportLoop = arg1 != 0;
        m_AnimationTransportSpeed = floatArg[0];
        if (m_AnimationTransportPlaying)
            m_AnimationScrubEnabled = true;
        return 0;
    }
    case ENGINE_HOST_OP_SET_ANIMATION_CLIP: {
        uint64_t entityId = 0;
        if (!ParseU64(strArg, &entityId))
            return fail("set animation clip: strArg must be a decimal scene entity id");
        if (!m_Session)
            return fail("set animation clip: no editor session");
        Engine::Scene* scene = m_Session->GetEditScene();
        if (!scene)
            return fail("set animation clip: no edit scene");
        auto* object = FindSceneObjectById(*scene, entityId);
        if (!object)
            return fail("set animation clip: entity not found");
        auto* skin = object->GetComponent<Engine::SkinningComponent>();
        auto* mesh = object->GetComponent<Engine::MeshComponent>();
        const auto* entry =
            (skin && mesh && m_MeshRuntimeScene)
                ? m_MeshRuntimeScene->FindForTesting(mesh->GetMeshGuid())
                : nullptr;
        if (!entry || arg0 < 0 ||
            arg0 >= static_cast<int32_t>(entry->animations.size()))
            return fail("set animation clip: clip index out of range");
        skin->SetAnimation(
            entry->animations[static_cast<size_t>(arg0)]);
        skin->EvaluatePose();
        return 0;
    }
    case ENGINE_HOST_OP_SET_MESH_VERTEX_POSITIONS: {
        // Session-scoped mesh editing: absolute local positions applied
        // all-or-nothing to the entity's runtime mesh (shared data, so
        // every instance of the asset deforms; never persisted).
        if (!strArg || std::strlen(strArg) > 1024 * 1024)
            return fail("set mesh vertices: payload missing or oversized");
        nlohmann::json payload;
        try {
            payload = nlohmann::json::parse(strArg);
        } catch (...) {
            return fail("set mesh vertices: invalid JSON payload");
        }
        if (!payload.is_object() || !payload.contains("entity") ||
            !payload["entity"].is_number_unsigned() ||
            !payload.contains("moves") || !payload["moves"].is_array() ||
            payload["moves"].empty() || payload["moves"].size() > 4096)
            return fail("set mesh vertices: malformed payload");
        if (!m_Session)
            return fail("set mesh vertices: no editor session");
        Engine::Scene* scene = m_Session->GetEditScene();
        if (!scene)
            return fail("set mesh vertices: no edit scene");
        const uint64_t entityId = payload["entity"].get<uint64_t>();
        auto* object = FindSceneObjectById(*scene, entityId);
        if (!object)
            return fail("set mesh vertices: entity not found");
        auto* meshComp = object->GetComponent<Engine::MeshComponent>();
        auto mesh = meshComp ? meshComp->GetMesh() : nullptr;
        if (!mesh)
            return fail("set mesh vertices: entity has no mesh");
        struct Move { size_t index; float x, y, z; };
        std::vector<Move> moves;
        moves.reserve(payload["moves"].size());
        for (const auto& entry : payload["moves"]) {
            if (!entry.is_array() || entry.size() != 4 ||
                !entry[0].is_number_unsigned() || !entry[1].is_number() ||
                !entry[2].is_number() || !entry[3].is_number())
                return fail("set mesh vertices: malformed move entry");
            const uint64_t index = entry[0].get<uint64_t>();
            const float x = entry[1].get<float>();
            const float y = entry[2].get<float>();
            const float z = entry[3].get<float>();
            if (index >= mesh->GetVertices().size() ||
                !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
                return fail("set mesh vertices: move out of range");
            moves.push_back({static_cast<size_t>(index), x, y, z});
        }
        std::vector<Engine::Vertex3D> vertices = mesh->GetVertices();
        for (const Move& move : moves) {
            vertices[move.index].position =
                Engine::Vec3(move.x, move.y, move.z);
        }
        mesh->SetVertices(std::move(vertices));
        if (m_MeshRuntimeScene) {
            if (const auto* entry = m_MeshRuntimeScene->FindForTesting(
                    meshComp->GetMeshGuid());
                entry && entry->asset) {
                auto& assetVerts = entry->asset->vertices;
                for (const Move& move : moves) {
                    if (move.index < assetVerts.size()) {
                        assetVerts[move.index].position[0] = move.x;
                        assetVerts[move.index].position[1] = move.y;
                        assetVerts[move.index].position[2] = move.z;
                    }
                }
            }
        }
        return 0;
    }
    case ENGINE_HOST_OP_DELETE_MESH_FACES: {
        if (!strArg || std::strlen(strArg) > 1024 * 1024)
            return fail("delete mesh faces: payload missing or oversized");
        nlohmann::json payload;
        try {
            payload = nlohmann::json::parse(strArg);
        } catch (...) {
            return fail("delete mesh faces: invalid JSON payload");
        }
        if (!payload.contains("faces") || !payload["faces"].is_array() ||
            payload["faces"].empty() || payload["faces"].size() > 65536)
            return fail("delete mesh faces: malformed payload");
        if (!m_Session)
            return fail("delete mesh faces: no editor session");
        Engine::GameObject* object = nullptr;
        std::shared_ptr<Engine::Mesh> mesh;
        std::string error;
        if (!ResolveMeshEditTarget(m_Session->GetEditScene(), payload,
                                   &object, &mesh, &error))
            return fail(("delete mesh faces: " + error).c_str());
        const auto& oldIndices = mesh->GetIndices();
        const size_t faceCount = oldIndices.size() / 3;
        std::unordered_set<uint32_t> dead;
        for (const auto& entry : payload["faces"]) {
            if (!entry.is_number_unsigned())
                return fail("delete mesh faces: malformed face entry");
            const uint64_t face = entry.get<uint64_t>();
            if (face >= faceCount)
                return fail("delete mesh faces: face out of range");
            dead.insert(static_cast<uint32_t>(face));
        }
        std::vector<uint32_t> kept;
        kept.reserve(oldIndices.size());
        for (size_t f = 0; f < faceCount; ++f) {
            if (dead.count(static_cast<uint32_t>(f)) != 0)
                continue;
            kept.push_back(oldIndices[f * 3]);
            kept.push_back(oldIndices[f * 3 + 1]);
            kept.push_back(oldIndices[f * 3 + 2]);
        }
        mesh->SetIndices(std::move(kept));
        mesh->SetSpans({});
        if (m_MeshRuntimeScene) {
            if (auto* mc2 = object->GetComponent<Engine::MeshComponent>()) {
                if (const auto* entry = m_MeshRuntimeScene->FindForTesting(
                        mc2->GetMeshGuid());
                    entry && entry->asset) {
                    auto& asset = *entry->asset;
                    std::vector<uint32_t> keptAsset;
                    const size_t assetFaces = asset.indices.size() / 3;
                    for (size_t f = 0; f < assetFaces; ++f) {
                        if (dead.count(static_cast<uint32_t>(f)) != 0)
                            continue;
                        keptAsset.push_back(asset.indices[f * 3]);
                        keptAsset.push_back(asset.indices[f * 3 + 1]);
                        keptAsset.push_back(asset.indices[f * 3 + 2]);
                    }
                    asset.indices = std::move(keptAsset);
                    CollapseAssetSpans(asset);
                }
            }
        }
        return 0;
    }
    case ENGINE_HOST_OP_DELETE_MESH_VERTICES: {
        if (!strArg || std::strlen(strArg) > 1024 * 1024)
            return fail("delete mesh vertices: payload missing or oversized");
        nlohmann::json payload;
        try {
            payload = nlohmann::json::parse(strArg);
        } catch (...) {
            return fail("delete mesh vertices: invalid JSON payload");
        }
        if (!payload.contains("vertices") ||
            !payload["vertices"].is_array() ||
            payload["vertices"].empty() || payload["vertices"].size() > 65536)
            return fail("delete mesh vertices: malformed payload");
        if (!m_Session)
            return fail("delete mesh vertices: no editor session");
        Engine::GameObject* object = nullptr;
        std::shared_ptr<Engine::Mesh> mesh;
        std::string error;
        if (!ResolveMeshEditTarget(m_Session->GetEditScene(), payload,
                                   &object, &mesh, &error))
            return fail(("delete mesh vertices: " + error).c_str());
        const size_t vertexCount = mesh->GetVertices().size();
        std::unordered_set<uint32_t> dead;
        for (const auto& entry : payload["vertices"]) {
            if (!entry.is_number_unsigned())
                return fail("delete mesh vertices: malformed vertex entry");
            const uint64_t vertex = entry.get<uint64_t>();
            if (vertex >= vertexCount)
                return fail("delete mesh vertices: vertex out of range");
            dead.insert(static_cast<uint32_t>(vertex));
        }
        std::vector<int64_t> remap(vertexCount, -1);
        std::vector<Engine::Vertex3D> keptVerts;
        keptVerts.reserve(vertexCount - dead.size());
        for (size_t i = 0; i < vertexCount; ++i) {
            if (dead.count(static_cast<uint32_t>(i)) != 0)
                continue;
            remap[i] = static_cast<int64_t>(keptVerts.size());
            keptVerts.push_back(mesh->GetVertices()[i]);
        }
        const auto& oldIndices = mesh->GetIndices();
        std::vector<uint32_t> kept;
        for (size_t f = 0; f + 2 < oldIndices.size(); f += 3) {
            const int64_t a = remap[oldIndices[f]];
            const int64_t b = remap[oldIndices[f + 1]];
            const int64_t c = remap[oldIndices[f + 2]];
            if (a < 0 || b < 0 || c < 0)
                continue;
            kept.push_back(static_cast<uint32_t>(a));
            kept.push_back(static_cast<uint32_t>(b));
            kept.push_back(static_cast<uint32_t>(c));
        }
        if (m_MeshRuntimeScene) {
            if (auto* mc2 = object->GetComponent<Engine::MeshComponent>()) {
                if (const auto* entry = m_MeshRuntimeScene->FindForTesting(
                        mc2->GetMeshGuid());
                    entry && entry->asset) {
                    auto& asset = *entry->asset;
                    std::vector<Engine::AssetImport::MeshAssetVertex>
                        keptAssetVerts;
                    for (size_t i = 0; i < asset.vertices.size() &&
                                        i < remap.size();
                         ++i) {
                        if (remap[i] >= 0)
                            keptAssetVerts.push_back(asset.vertices[i]);
                    }
                    for (auto& morphTarget : asset.morphTargets) {
                        std::vector<std::array<float, 3>> keptDeltas;
                        std::vector<std::array<float, 3>> keptNormals;
                        for (size_t i = 0; i < morphTarget.deltas.size() &&
                                           i < remap.size();
                             ++i) {
                            if (remap[i] < 0)
                                continue;
                            keptDeltas.push_back(morphTarget.deltas[i]);
                            if (i < morphTarget.normalDeltas.size())
                                keptNormals.push_back(
                                    morphTarget.normalDeltas[i]);
                        }
                        morphTarget.deltas = std::move(keptDeltas);
                        morphTarget.normalDeltas = std::move(keptNormals);
                    }
                    asset.vertices = std::move(keptAssetVerts);
                    asset.indices = kept;
                    CollapseAssetSpans(asset);
                }
            }
        }
        mesh->SetVertices(std::move(keptVerts));
        mesh->SetIndices(std::move(kept));
        mesh->SetSpans({});
        return 0;
    }
    case ENGINE_HOST_OP_EXTRUDE_MESH_FACES: {
        if (!strArg || std::strlen(strArg) > 1024 * 1024)
            return fail("extrude mesh faces: payload missing or oversized");
        nlohmann::json payload;
        try {
            payload = nlohmann::json::parse(strArg);
        } catch (...) {
            return fail("extrude mesh faces: invalid JSON payload");
        }
        if (!payload.contains("faces") || !payload["faces"].is_array() ||
            payload["faces"].empty() || payload["faces"].size() > 65536 ||
            !payload.contains("offset") ||
            !payload["offset"].is_array() || payload["offset"].size() != 3 ||
            !payload["offset"][0].is_number() ||
            !payload["offset"][1].is_number() ||
            !payload["offset"][2].is_number())
            return fail("extrude mesh faces: malformed payload");
        const float ox = payload["offset"][0].get<float>();
        const float oy = payload["offset"][1].get<float>();
        const float oz = payload["offset"][2].get<float>();
        if (!std::isfinite(ox) || !std::isfinite(oy) || !std::isfinite(oz))
            return fail("extrude mesh faces: offset must be finite");
        if (!m_Session)
            return fail("extrude mesh faces: no editor session");
        Engine::GameObject* object = nullptr;
        std::shared_ptr<Engine::Mesh> mesh;
        std::string error;
        if (!ResolveMeshEditTarget(m_Session->GetEditScene(), payload,
                                   &object, &mesh, &error))
            return fail(("extrude mesh faces: " + error).c_str());
        const auto& oldIndices = mesh->GetIndices();
        const size_t faceCount = oldIndices.size() / 3;
        std::vector<uint32_t> faces;
        for (const auto& entry : payload["faces"]) {
            if (!entry.is_number_unsigned())
                return fail("extrude mesh faces: malformed face entry");
            const uint64_t face = entry.get<uint64_t>();
            if (face >= faceCount)
                return fail("extrude mesh faces: face out of range");
            faces.push_back(static_cast<uint32_t>(face));
        }
        std::vector<Engine::Vertex3D> vertices = mesh->GetVertices();
        std::vector<uint32_t> indices = oldIndices;
        for (const uint32_t face : faces) {
            const uint32_t a = oldIndices[face * 3];
            const uint32_t b = oldIndices[face * 3 + 1];
            const uint32_t c = oldIndices[face * 3 + 2];
            const uint32_t na = static_cast<uint32_t>(vertices.size());
            for (const uint32_t src : {a, b, c}) {
                Engine::Vertex3D nv = vertices[src];
                nv.position.x += ox;
                nv.position.y += oy;
                nv.position.z += oz;
                vertices.push_back(nv);
            }
            const auto addSide = [&](uint32_t x, uint32_t y, uint32_t nx,
                                     uint32_t ny) {
                indices.push_back(x);
                indices.push_back(y);
                indices.push_back(ny);
                indices.push_back(x);
                indices.push_back(ny);
                indices.push_back(nx);
            };
            indices.push_back(na);
            indices.push_back(na + 1);
            indices.push_back(na + 2);
            addSide(a, b, na, na + 1);
            addSide(b, c, na + 1, na + 2);
            addSide(c, a, na + 2, na);
        }
        if (m_MeshRuntimeScene) {
            if (auto* mc2 = object->GetComponent<Engine::MeshComponent>()) {
                if (const auto* entry = m_MeshRuntimeScene->FindForTesting(
                        mc2->GetMeshGuid());
                    entry && entry->asset) {
                    auto& asset = *entry->asset;
                    const auto assetOldIndices = asset.indices;
                    const size_t assetFaceCount = assetOldIndices.size() / 3;
                    for (const uint32_t face : faces) {
                        if (face >= assetFaceCount)
                            continue;
                        const uint32_t a = assetOldIndices[face * 3];
                        const uint32_t b = assetOldIndices[face * 3 + 1];
                        const uint32_t c = assetOldIndices[face * 3 + 2];
                        const uint32_t na =
                            static_cast<uint32_t>(asset.vertices.size());
                        for (const uint32_t src : {a, b, c}) {
                            auto nv = asset.vertices[src];
                            nv.position[0] += ox;
                            nv.position[1] += oy;
                            nv.position[2] += oz;
                            asset.vertices.push_back(nv);
                            for (auto& morphTarget : asset.morphTargets) {
                                morphTarget.deltas.push_back(
                                    src < morphTarget.deltas.size()
                                        ? morphTarget.deltas[src]
                                        : std::array<float, 3>{0.f, 0.f, 0.f});
                                if (!morphTarget.normalDeltas.empty())
                                    morphTarget.normalDeltas.push_back(
                                        src < morphTarget.normalDeltas.size()
                                            ? morphTarget.normalDeltas[src]
                                            : std::array<float, 3>{0.f, 0.f,
                                                                   0.f});
                            }
                        }
                        const auto addAssetSide =
                            [&](uint32_t x, uint32_t y, uint32_t nx,
                                uint32_t ny) {
                                asset.indices.push_back(x);
                                asset.indices.push_back(y);
                                asset.indices.push_back(ny);
                                asset.indices.push_back(x);
                                asset.indices.push_back(ny);
                                asset.indices.push_back(nx);
                            };
                        asset.indices.push_back(na);
                        asset.indices.push_back(na + 1);
                        asset.indices.push_back(na + 2);
                        addAssetSide(a, b, na, na + 1);
                        addAssetSide(b, c, na + 1, na + 2);
                        addAssetSide(c, a, na + 2, na);
                    }
                    CollapseAssetSpans(asset);
                }
            }
        }
        mesh->SetVertices(std::move(vertices));
        mesh->SetIndices(std::move(indices));
        mesh->SetSpans({});
        return 0;
    }
    case ENGINE_HOST_OP_SAVE_MESH_ASSET: {
        if (!m_Session)
            return fail("save mesh asset: no editor session");
        Engine::Scene* scene = m_Session->GetEditScene();
        if (!scene)
            return fail("save mesh asset: no edit scene");
        uint64_t entityId = 0;
        if (!ParseU64(strArg, &entityId))
            return fail("save mesh asset: strArg must be a decimal scene entity id");
        auto* object = FindSceneObjectById(*scene, entityId);
        if (!object)
            return fail("save mesh asset: entity not found");
        auto* meshComp = object->GetComponent<Engine::MeshComponent>();
        if (!meshComp || !m_MeshRuntimeScene)
            return fail("save mesh asset: entity has no mesh");
        const auto* entry =
            m_MeshRuntimeScene->FindForTesting(meshComp->GetMeshGuid());
        if (!entry || !entry->asset)
            return fail("save mesh asset: no retained asset for entity");
        const Engine::AssetImport::MeshImportIR ir =
            Engine::AssetImport::MeshAssetToImportIR(*entry->asset);
        const std::string bytes =
            Engine::AssetImport::SerializeMeshAssetJson(ir);
        if (!m_Session->SaveMeshAssetFile(entry->assetPath, bytes))
            return fail("save mesh asset: write/publish failed");
        return 0;
    }
    case ENGINE_HOST_OP_REPLACE_MESH_GEOMETRY: {
        // Session mesh-edit undo/redo restore: whole-geometry replace
        // (positions/normals/uv0 + indices) on runtime mesh and the
        // retained asset. Per-vertex fields beyond pos/normal/uv0 are
        // preserved for surviving indices and cloned from vertex 0 for
        // appended ones (documented snapshot-restore limitation).
        if (!strArg || std::strlen(strArg) > 32 * 1024 * 1024)
            return fail("replace mesh geometry: payload missing or oversized");
        nlohmann::json payload;
        try {
            payload = nlohmann::json::parse(strArg);
        } catch (...) {
            return fail("replace mesh geometry: invalid JSON payload");
        }
        const auto vec3Ok = [](const nlohmann::json& v) {
            return v.is_array() && v.size() == 3 && v[0].is_number() &&
                   v[1].is_number() && v[2].is_number();
        };
        const auto vec2Ok = [](const nlohmann::json& v) {
            return v.is_array() && v.size() == 2 && v[0].is_number() &&
                   v[1].is_number();
        };
        if (!payload.contains("positions") || !payload.contains("normals") ||
            !payload.contains("uvs") || !payload.contains("indices") ||
            !payload["positions"].is_array() ||
            !payload["normals"].is_array() || !payload["uvs"].is_array() ||
            !payload["indices"].is_array())
            return fail("replace mesh geometry: malformed payload");
        const size_t count = payload["positions"].size();
        if (count == 0 || count > (1u << 20) ||
            payload["normals"].size() != count ||
            payload["uvs"].size() != count ||
            payload["indices"].size() % 3 != 0 ||
            payload["indices"].size() > (3u << 20))
            return fail("replace mesh geometry: malformed payload sizes");
        std::vector<std::array<float, 3>> positions;
        std::vector<std::array<float, 3>> normals;
        std::vector<std::array<float, 2>> uvs;
        positions.reserve(count);
        normals.reserve(count);
        uvs.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            if (!vec3Ok(payload["positions"][i]) ||
                !vec3Ok(payload["normals"][i]) ||
                !vec2Ok(payload["uvs"][i]))
                return fail("replace mesh geometry: malformed vertex entry");
            const std::array<float, 3> p{
                payload["positions"][i][0].get<float>(),
                payload["positions"][i][1].get<float>(),
                payload["positions"][i][2].get<float>()};
            const std::array<float, 3> n{
                payload["normals"][i][0].get<float>(),
                payload["normals"][i][1].get<float>(),
                payload["normals"][i][2].get<float>()};
            const std::array<float, 2> t{
                payload["uvs"][i][0].get<float>(),
                payload["uvs"][i][1].get<float>()};
            if (!std::isfinite(p[0]) || !std::isfinite(p[1]) ||
                !std::isfinite(p[2]) || !std::isfinite(n[0]) ||
                !std::isfinite(n[1]) || !std::isfinite(n[2]) ||
                !std::isfinite(t[0]) || !std::isfinite(t[1]))
                return fail("replace mesh geometry: non-finite vertex data");
            positions.push_back(p);
            normals.push_back(n);
            uvs.push_back(t);
        }
        std::vector<uint32_t> indices;
        indices.reserve(payload["indices"].size());
        for (const auto& entry : payload["indices"]) {
            if (!entry.is_number_unsigned())
                return fail("replace mesh geometry: malformed index entry");
            const uint64_t index = entry.get<uint64_t>();
            if (index >= count)
                return fail("replace mesh geometry: index out of range");
            indices.push_back(static_cast<uint32_t>(index));
        }
        if (!m_Session)
            return fail("replace mesh geometry: no editor session");
        Engine::GameObject* object = nullptr;
        std::shared_ptr<Engine::Mesh> mesh;
        std::string error;
        if (!ResolveMeshEditTarget(m_Session->GetEditScene(), payload,
                                   &object, &mesh, &error))
            return fail(("replace mesh geometry: " + error).c_str());
        const auto& oldVerts = mesh->GetVertices();
        std::vector<Engine::Vertex3D> vertices;
        vertices.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            Engine::Vertex3D v = i < oldVerts.size()
                                     ? oldVerts[i]
                                     : (oldVerts.empty()
                                            ? Engine::Vertex3D{}
                                            : oldVerts[0]);
            v.position.x = positions[i][0];
            v.position.y = positions[i][1];
            v.position.z = positions[i][2];
            v.normal.x = normals[i][0];
            v.normal.y = normals[i][1];
            v.normal.z = normals[i][2];
            v.texCoord.x = uvs[i][0];
            v.texCoord.y = uvs[i][1];
            vertices.push_back(v);
        }
        if (m_MeshRuntimeScene) {
            if (auto* mc2 = object->GetComponent<Engine::MeshComponent>()) {
                if (const auto* entry = m_MeshRuntimeScene->FindForTesting(
                        mc2->GetMeshGuid());
                    entry && entry->asset) {
                    auto& asset = *entry->asset;
                    std::vector<Engine::AssetImport::MeshAssetVertex>
                        assetVerts;
                    assetVerts.reserve(count);
                    for (size_t i = 0; i < count; ++i) {
                        Engine::AssetImport::MeshAssetVertex v =
                            i < asset.vertices.size()
                                ? asset.vertices[i]
                                : (asset.vertices.empty()
                                       ? Engine::AssetImport::MeshAssetVertex{}
                                       : asset.vertices[0]);
                        v.position[0] = positions[i][0];
                        v.position[1] = positions[i][1];
                        v.position[2] = positions[i][2];
                        v.normal[0] = normals[i][0];
                        v.normal[1] = normals[i][1];
                        v.normal[2] = normals[i][2];
                        v.uv0[0] = uvs[i][0];
                        v.uv0[1] = uvs[i][1];
                        assetVerts.push_back(v);
                    }
                    for (auto& morphTarget : asset.morphTargets) {
                        morphTarget.deltas.resize(
                            count, std::array<float, 3>{0.f, 0.f, 0.f});
                        if (!morphTarget.normalDeltas.empty())
                            morphTarget.normalDeltas.resize(
                                count, std::array<float, 3>{0.f, 0.f, 0.f});
                    }
                    asset.vertices = std::move(assetVerts);
                    asset.indices = indices;
                    CollapseAssetSpans(asset);
                }
            }
        }
        mesh->SetVertices(std::move(vertices));
        mesh->SetIndices(std::move(indices));
        mesh->SetSpans({});
        return 0;
    }
    case ENGINE_HOST_OP_SPLIT_MESH_EDGES: {
        // Mesh-edit edge split: midpoints appended in face-traversal
        // order, faces retriangulated around them. Mirrors the VM's
        // MeshTopology.SplitEdges ordering/triangulation exactly.
        if (!strArg || std::strlen(strArg) > 1024 * 1024)
            return fail("split mesh edges: payload missing or oversized");
        nlohmann::json payload;
        try {
            payload = nlohmann::json::parse(strArg);
        } catch (...) {
            return fail("split mesh edges: invalid JSON payload");
        }
        if (!payload.contains("edges") || !payload["edges"].is_array() ||
            payload["edges"].empty() || payload["edges"].size() > 65536)
            return fail("split mesh edges: malformed payload");
        if (!m_Session)
            return fail("split mesh edges: no editor session");
        Engine::GameObject* object = nullptr;
        std::shared_ptr<Engine::Mesh> mesh;
        std::string error;
        if (!ResolveMeshEditTarget(m_Session->GetEditScene(), payload,
                                   &object, &mesh, &error))
            return fail(("split mesh edges: " + error).c_str());
        const auto& oldVerts = mesh->GetVertices();
        const auto& oldIndices = mesh->GetIndices();
        const uint64_t vertCount = oldVerts.size();
        std::unordered_set<uint64_t> wanted;
        for (const auto& entry : payload["edges"]) {
            if (!entry.is_array() || entry.size() != 2 ||
                !entry[0].is_number_unsigned() ||
                !entry[1].is_number_unsigned())
                return fail("split mesh edges: malformed edge entry");
            const uint64_t a = entry[0].get<uint64_t>();
            const uint64_t b = entry[1].get<uint64_t>();
            if (a == b || a >= vertCount || b >= vertCount)
                return fail("split mesh edges: edge out of range");
            wanted.insert((std::min(a, b) << 32) | std::max(a, b));
        }
        // Plan: midpoint assignments in face-traversal order + indices.
        struct SplitPlan { uint32_t a; uint32_t b; };
        std::vector<SplitPlan> plan;
        std::unordered_map<uint64_t, uint32_t> midpointOf;
        const auto edgeKey = [](uint32_t x, uint32_t y) -> uint64_t {
            return (static_cast<uint64_t>(std::min(x, y)) << 32) |
                   std::max(x, y);
        };
        std::vector<uint32_t> newIndices;
        newIndices.reserve(oldIndices.size() + plan.size() * 9);
        const size_t faceCount = oldIndices.size() / 3;
        for (size_t f = 0; f < faceCount; ++f) {
            const uint32_t c[3] = {oldIndices[f * 3], oldIndices[f * 3 + 1],
                                   oldIndices[f * 3 + 2]};
            int32_t mids[3] = {-1, -1, -1};
            int splits = 0;
            for (int e = 0; e < 3; ++e) {
                const uint32_t a = c[e];
                const uint32_t b = c[(e + 1) % 3];
                if (wanted.count(edgeKey(a, b)) == 0)
                    continue;
                const uint64_t key = edgeKey(a, b);
                const auto it = midpointOf.find(key);
                if (it != midpointOf.end()) {
                    mids[e] = static_cast<int32_t>(it->second);
                } else {
                    const uint32_t newIndex = static_cast<uint32_t>(
                        vertCount + plan.size());
                    midpointOf[key] = newIndex;
                    plan.push_back({a, b});
                    mids[e] = static_cast<int32_t>(newIndex);
                }
                ++splits;
            }
            const auto tri = [&](uint32_t x, uint32_t y, uint32_t z) {
                newIndices.push_back(x);
                newIndices.push_back(y);
                newIndices.push_back(z);
            };
            if (splits == 0) {
                tri(c[0], c[1], c[2]);
            } else if (splits == 3) {
                tri(c[0], mids[0], mids[2]);
                tri(mids[0], c[1], mids[1]);
                tri(mids[1], c[2], mids[2]);
                tri(mids[0], mids[1], mids[2]);
            } else if (splits == 1) {
                const int k = mids[0] >= 0 ? 0 : (mids[1] >= 0 ? 1 : 2);
                const uint32_t a = c[k];
                const uint32_t b = c[(k + 1) % 3];
                const uint32_t cc = c[(k + 2) % 3];
                tri(a, mids[k], cc);
                tri(mids[k], b, cc);
            } else {
                const int u = mids[0] < 0 ? 0 : (mids[1] < 0 ? 1 : 2);
                const uint32_t cc = c[u];
                const uint32_t aa = c[(u + 1) % 3];
                const uint32_t bb = c[(u + 2) % 3];
                const uint32_t m0 = mids[(u + 1) % 3];
                const uint32_t m1 = mids[(u + 2) % 3];
                tri(cc, aa, m0);
                tri(m0, bb, m1);
                tri(m0, m1, cc);
            }
        }
        std::vector<Engine::Vertex3D> vertices = oldVerts;
        for (const SplitPlan& p : plan) {
            Engine::Vertex3D nv = oldVerts[p.a];
            const Engine::Vertex3D& va = oldVerts[p.a];
            const Engine::Vertex3D& vb = oldVerts[p.b];
            nv.position.x = (va.position.x + vb.position.x) * 0.5f;
            nv.position.y = (va.position.y + vb.position.y) * 0.5f;
            nv.position.z = (va.position.z + vb.position.z) * 0.5f;
            float nx = va.normal.x + vb.normal.x;
            float ny = va.normal.y + vb.normal.y;
            float nz = va.normal.z + vb.normal.z;
            const float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (nl > 1e-9f) {
                nv.normal.x = nx / nl;
                nv.normal.y = ny / nl;
                nv.normal.z = nz / nl;
            }
            nv.texCoord.x = (va.texCoord.x + vb.texCoord.x) * 0.5f;
            nv.texCoord.y = (va.texCoord.y + vb.texCoord.y) * 0.5f;
            vertices.push_back(nv);
        }
        if (m_MeshRuntimeScene) {
            if (auto* mc2 = object->GetComponent<Engine::MeshComponent>()) {
                if (const auto* entry = m_MeshRuntimeScene->FindForTesting(
                        mc2->GetMeshGuid());
                    entry && entry->asset &&
                    entry->asset->indices.size() == oldIndices.size()) {
                    auto& asset = *entry->asset;
                    const auto assetOldVerts = asset.vertices;
                    for (const SplitPlan& p : plan) {
                        if (p.a >= assetOldVerts.size() ||
                            p.b >= assetOldVerts.size())
                            continue;
                        const auto& va = assetOldVerts[p.a];
                        const auto& vb = assetOldVerts[p.b];
                        auto nv = va;
                        for (int i = 0; i < 3; ++i) {
                            nv.position[i] =
                                (va.position[i] + vb.position[i]) * 0.5f;
                            nv.normal[i] =
                                (va.normal[i] + vb.normal[i]) * 0.5f;
                        }
                        const float nl = std::sqrt(nv.normal[0] * nv.normal[0] +
                                                   nv.normal[1] * nv.normal[1] +
                                                   nv.normal[2] * nv.normal[2]);
                        if (nl > 1e-9f) {
                            nv.normal[0] /= nl;
                            nv.normal[1] /= nl;
                            nv.normal[2] /= nl;
                        }
                        nv.uv0[0] = (va.uv0[0] + vb.uv0[0]) * 0.5f;
                        nv.uv0[1] = (va.uv0[1] + vb.uv0[1]) * 0.5f;
                        asset.vertices.push_back(nv);
                        for (auto& morphTarget : asset.morphTargets) {
                            std::array<float, 3> avg{0.f, 0.f, 0.f};
                            if (p.a < morphTarget.deltas.size() &&
                                p.b < morphTarget.deltas.size()) {
                                for (int i = 0; i < 3; ++i)
                                    avg[i] = (morphTarget.deltas[p.a][i] +
                                              morphTarget.deltas[p.b][i]) *
                                             0.5f;
                            }
                            morphTarget.deltas.push_back(avg);
                            if (!morphTarget.normalDeltas.empty()) {
                                std::array<float, 3> navg{0.f, 0.f, 0.f};
                                if (p.a < morphTarget.normalDeltas.size() &&
                                    p.b < morphTarget.normalDeltas.size()) {
                                    for (int i = 0; i < 3; ++i)
                                        navg[i] =
                                            (morphTarget.normalDeltas[p.a][i] +
                                             morphTarget.normalDeltas[p.b][i]) *
                                            0.5f;
                                }
                                morphTarget.normalDeltas.push_back(navg);
                            }
                        }
                    }
                    asset.indices = newIndices;
                    CollapseAssetSpans(asset);
                }
            }
        }
        mesh->SetVertices(std::move(vertices));
        mesh->SetIndices(std::move(newIndices));
        mesh->SetSpans({});
        return 0;
    }
    case ENGINE_HOST_OP_SET_RENDER_EXPOSURE: {
        if (!m_Application)
            return failPresentation("set render exposure: runtime unavailable");
        if (!floatArg || !std::isfinite(floatArg[0]) || floatArg[0] < 0.05f ||
            floatArg[0] > 16.0f)
            return failPresentation(
                "set render exposure: exposure outside [0.05, 16]");
        m_Application->SetProductionExposure(floatArg[0]);
        return 0;
    }
    case ENGINE_HOST_OP_SET_ENVIRONMENT_SOURCE: {
        if (!m_Application)
            return fail("set environment source: runtime unavailable");
        const char* path = strArg ? strArg : "";
        if (*path == '\0')
            return fail("set environment source: path must not be empty");
        // Rebaking performs GL texture/FBO work, so bracket it exactly like
        // the presentation readback: make the persistent context current on
        // this (runtime) thread, bake, then uncurrent so the frame-boundary
        // `graphicsCurrent == 0` invariant holds. A failed bake (missing
        // file, incomplete FBO) is still a successful dispatch: the
        // attempted path and baked=0 are reported by GET_ENVIRONMENT_STATE.
        if (MakeRuntimeContextCurrent() != 0)
            return fail("set environment source: failed to make GL context current");
        (void)m_Application->SetProductionIBLSourcePath(path);
        if (m_GraphicsFactory) m_GraphicsFactory->UncurrentPersistentContext();
        return 0;
    }
    case ENGINE_HOST_OP_BAKE_LIGHT_PROBE: {
        if (!m_Application || !m_RenderContext || !m_Session)
            return fail("bake light probe: runtime unavailable");
        uint64_t entityId = 0;
        if (!ParseU64(strArg, &entityId))
            return fail("bake light probe: strArg must be a decimal scene entity id");
        auto* scene = m_Session->GetEditScene();
        if (!scene)
            return fail("bake light probe: no edit scene");
        auto* object = FindSceneObjectById(*scene, entityId);
        if (!object)
            return fail("bake light probe: entity not found");
        if (MakeRuntimeContextCurrent() != 0)
            return fail("bake light probe: failed to make GL context current");
        const bool baked =
            m_Application->BakeLightProbe(*scene, object, *m_RenderContext);
        if (m_GraphicsFactory) m_GraphicsFactory->UncurrentPersistentContext();
        if (!baked)
            return fail("bake light probe: entity has no enabled LightProbeComponent or capture failed");
        return 0;
    }
    case ENGINE_HOST_OP_BAKE_NAVMESH: {
        if (!m_Application || !m_Session || !m_Session->GetEditScene())
            return fail("bake navmesh: runtime unavailable");
        float cellSize = 0.5f;
        float agentRadius = 0.35f;
        float agentHeight = 1.8f;
        if (floatArg) {
            cellSize = floatArg[0];
            agentRadius = floatArg[1];
            agentHeight = floatArg[2];
            if (!std::isfinite(cellSize) || !std::isfinite(agentRadius) ||
                !std::isfinite(agentHeight) || cellSize < 0.05f ||
                cellSize > 10.0f || agentRadius < 0.0f ||
                agentRadius > 10.0f || agentHeight < 0.1f ||
                agentHeight > 10.0f)
                return fail("bake navmesh: agent parameters out of range");
        }
        if (!m_Application->BakeNavMesh(*m_Session->GetEditScene(), cellSize,
                                       agentRadius, agentHeight))
            return fail("bake navmesh: scene has no mesh bounds to bake from");
        return 0;
    }
    case ENGINE_HOST_OP_FIND_NAVMESH_PATH: {
        if (!m_Application)
            return fail("find navmesh path: runtime unavailable");
        if (!floatArg)
            return fail("find navmesh path: floatArg = [fromXYZ, toXYZ] required");
        for (int i = 0; i < 6; ++i) {
            if (!std::isfinite(floatArg[i]))
                return fail("find navmesh path: coordinates must be finite");
        }
        if (!m_Application->ProductionNavMeshBuilt())
            return fail("find navmesh path: navmesh not baked");
        std::vector<Engine::Vec3> path;
        (void)m_Application->FindNavMeshPath(
            Engine::Vec3(floatArg[0], floatArg[1], floatArg[2]),
            Engine::Vec3(floatArg[3], floatArg[4], floatArg[5]), path);
        return 0;
    }
    case ENGINE_HOST_OP_EXECUTE_EDITOR_SCRIPT: {
        const char* path = strArg ? strArg : "";
        if (*path == '\0')
            return fail("execute editor script: path must not be empty");
        EditorScriptHost host;
        std::vector<EditorScriptOp> ops;
        std::string error;
        const char* seedName = strArg2 ? strArg2 : "";
        double seedX = 0.0, seedY = 0.0, seedZ = 0.0;
        if (*seedName && floatArg && std::isfinite(floatArg[0]) &&
            std::isfinite(floatArg[1]) && std::isfinite(floatArg[2])) {
            seedX = floatArg[0];
            seedY = floatArg[1];
            seedZ = floatArg[2];
        }
        EditorScriptProfile profile;
        const bool ok = host.Execute(path, seedName, seedX, seedY, seedZ,
                                     strArg3 ? strArg3 : "", &ops, &error,
                                     &profile);
        nlohmann::json doc;
        doc["ok"] = ok;
        doc["profile"] = {
            {"elapsedMicros", profile.elapsedMicros},
            {"instructions", profile.instructions},
            {"memoryPeakBytes", profile.memoryPeakBytes},
            {"allocatedBytes", profile.allocatedBytes},
        };
        if (ok) {
            nlohmann::json arr = nlohmann::json::array();
            for (const auto& op : ops) {
                nlohmann::json entry;
                entry["op"] = op.kind;
                if (op.kind == "select" || op.kind == "setPosition" ||
                    op.kind == "createEntity" || op.kind == "deleteEntity")
                    entry["name"] = op.name;
                if (op.kind == "setPosition") {
                    entry["x"] = op.x;
                    entry["y"] = op.y;
                    entry["z"] = op.z;
                } else if (op.kind == "moveSelected") {
                    entry["dx"] = op.x;
                    entry["dy"] = op.y;
                    entry["dz"] = op.z;
                } else if (op.kind == "log") {
                    entry["message"] = op.message;
                }
                arr.push_back(std::move(entry));
            }
            doc["ops"] = std::move(arr);
            m_EditorScriptResultJson = doc.dump();
            if (m_EditorScriptResultJson.size() > kMaxEditorScriptResultBytes) {
                const std::string message = "script result exceeds 4 MiB";
                nlohmann::json failure;
                failure["ok"] = false;
                failure["ops"] = nlohmann::json::array();
                failure["error"] = message;
                m_EditorScriptResultJson = failure.dump();
                return fail(("execute editor script: " + message).c_str());
            }
            return 0;
        }
        doc["error"] = error;
        doc["ops"] = nlohmann::json::array();
        m_EditorScriptResultJson = doc.dump();
        if (m_EditorScriptResultJson.size() > kMaxEditorScriptResultBytes) {
            const std::string message = "script error exceeds 4 MiB";
            nlohmann::json failure;
            failure["ok"] = false;
            failure["ops"] = nlohmann::json::array();
            failure["error"] = message;
            m_EditorScriptResultJson = failure.dump();
        }
        return fail(("execute editor script: " + error).c_str());
    }
    case ENGINE_HOST_OP_SET_WEIGHT_BONE: {
        if (!m_Application)
            return fail("set weight bone: runtime unavailable");
        // The empty name is the documented "max influence" mode. The renderer
        // decides per-skeleton whether the name exists; the bridge must not
        // reject an unknown name because the scene can legitimately not own it
        // yet (e.g. the picker kept a stale name after a scene swap).
        m_Application->SetProductionWeightBoneName(strArg ? strArg : "");
        return 0;
    }

    default:
        if (result) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_INVALID_STATE,
                               ENGINE_HOST_STAGE_EDIT,
                               "operation is not a dispatch op");
        }
        return -1;
    }
}

int32_t EngineHost::ExecuteFetchOp(int32_t op,
                                   int32_t arg0,
                                   const char* strArg,
                                   const char* strArg2,
                                   const char* strArg3,
                                   uint8_t* outBuffer,
                                   int32_t capacity,
                                   RuntimeResult* result) {
    if (!outBuffer || capacity <= 0) {
        if (result) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_INVALID_STATE,
                               ENGINE_HOST_STAGE_EDIT,
                               "fetch op requires a non-empty output buffer");
        }
        return -1;
    }

    auto copyString = [&](const std::string& value) {
        const int32_t length = static_cast<int32_t>(value.size());
        const int32_t copy = length < capacity - 1 ? length : capacity - 1;
        if (copy > 0) {
            std::memcpy(outBuffer, value.data(), static_cast<size_t>(copy));
        }
        outBuffer[copy] = 0;
        return length;
    };

    auto fail = [&](const char* fallback) {
        const std::string& last = m_Session ? m_Session->GetLastError()
                                            : std::string();
        const std::string diagnostic = last.empty() ? std::string(fallback) : last;
        RecordEditFailure(diagnostic);
        if (result) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_SESSION_FAILED,
                               ENGINE_HOST_STAGE_EDIT,
                               diagnostic.c_str());
        }
        return -1;
    };

    std::string value;
    switch (op) {
    case ENGINE_HOST_OP_GET_PRESENTATION_SURFACE_STATE:
        return FetchPresentationSurfaceState(outBuffer, capacity, result);
    case ENGINE_HOST_OP_GET_PRESENTATION_SHARED_TEXTURE:
        return FetchPresentationSharedTexture(outBuffer, capacity, result);
    case ENGINE_HOST_OP_GET_VIEW_MODE: {
        if (capacity < static_cast<int32_t>(sizeof(int32_t)))
            return fail("get view mode: output buffer too small");
        int32_t mode = kViewModeUnset;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            mode = m_RequestedViewMode;
        }
        if (mode == kViewModeUnset) {
            mode = Engine::ViewModeToShaderInt(
                m_Application ? m_Application->ProductionViewMode()
                              : Engine::ViewMode::Normal);
        }
        std::memcpy(outBuffer, &mode, sizeof(mode));
        return static_cast<int32_t>(sizeof(mode));
    }
    case ENGINE_HOST_OP_GET_DRAW_CALLS: {
        if (capacity < static_cast<int32_t>(sizeof(uint32_t)))
            return fail("get draw calls: output buffer too small");
        const uint32_t drawCalls = m_LastFrameDrawCalls.load();
        std::memcpy(outBuffer, &drawCalls, sizeof(drawCalls));
        return static_cast<int32_t>(sizeof(drawCalls));
    }
    case ENGINE_HOST_OP_GET_FLY_SPEED: {
        if (capacity < static_cast<int32_t>(sizeof(float)))
            return fail("get fly speed: output buffer too small");
        float speed = kFlySpeedUnset;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            speed = m_RequestedFlySpeed;
        }
        if (speed == kFlySpeedUnset) {
            const auto* camera = m_Application
                ? m_Application->GetProduction3DCamera() : nullptr;
            speed = camera ? camera->GetFlySpeed()
                           : Engine::EditorCamera::kDefaultFlySpeed;
        }
        std::memcpy(outBuffer, &speed, sizeof(speed));
        return static_cast<int32_t>(sizeof(speed));
    }
    case ENGINE_HOST_OP_GET_RENDER_FRAME_METADATA: {
        if (capacity < static_cast<int32_t>(sizeof(RenderFrameMetadataV1)))
            return fail("get render frame metadata: output buffer too small");
        RenderFrameMetadataV1 metadata{};
        metadata.struct_size = sizeof(metadata);
        metadata.version = 1;
        metadata.frame_id = m_FrameId.load();
        metadata.document_revision = m_FrameDocumentRevision;
        metadata.projection_generation = m_FrameProjectionGeneration;
        metadata.scene_generation = m_FrameSceneGeneration;
        metadata.surface_generation = m_FrameSurfaceGeneration;
        metadata.viewport_id = 1;
        metadata.draw_calls = m_LastFrameDrawCalls.load();
        metadata.entity_count = m_FrameEntityCount;
        std::memcpy(outBuffer, &metadata, sizeof(metadata));
        return static_cast<int32_t>(sizeof(metadata));
    }
    case ENGINE_HOST_OP_GET_RENDER_STATS: {
        if (capacity < static_cast<int32_t>(sizeof(RenderStatsV1)))
            return fail("get render stats: output buffer too small");
        RenderStatsV1 stats{};
        stats.struct_size = sizeof(stats);
        stats.version = 1;
        stats.draw_calls = m_LastFrameDrawCalls.load();
        stats.triangles = m_LastFrameTriangles.load();
        stats.vertices = m_LastFrameVertices.load();
        stats.entity_count = m_FrameEntityCount;
        std::memcpy(outBuffer, &stats, sizeof(stats));
        return static_cast<int32_t>(sizeof(stats));
    }
    case ENGINE_HOST_OP_GET_ENVIRONMENT_STATE: {
        if (capacity < static_cast<int32_t>(sizeof(EnvironmentStateV1)))
            return fail("get environment state: output buffer too small");
        EnvironmentStateV1 state{};
        state.struct_size = sizeof(state);
        state.version = 1;
        if (m_Application) {
            state.active = m_Application->ProductionIBLActive() ? 1u : 0u;
            state.enabled = m_Application->ProductionIBLEnabled() ? 1u : 0u;
            state.baked = m_Application->ProductionIBLBaked() ? 1u : 0u;
            const std::string& path = m_Application->ProductionIBLSourcePath();
            const size_t copy = std::min(
                path.size(), sizeof(state.source_path) - 1);
            if (copy > 0)
                std::memcpy(state.source_path, path.data(), copy);
        }
        std::memcpy(outBuffer, &state, sizeof(state));
        return static_cast<int32_t>(sizeof(state));
    }
    case ENGINE_HOST_OP_GET_MATERIAL_PREVIEW: {
        // v1.49: render the preview sphere with the committed Material
        // asset's binding and return the standard frame packet. The render
        // runs on this (runtime) thread inside the fetch Submit, bracketed
        // by make-current/uncurrent exactly like presentation readback.
        const char* path = strArg ? strArg : "";
        if (*path == '\0')
            return fail("get material preview: path must not be empty");
        if (!m_Application || !m_RenderContext || !m_MeshRuntimeScene)
            return fail("get material preview: runtime unavailable");
        const int32_t required = ENGINE_HOST_MATERIAL_PREVIEW_PACKET_BYTES;
        if (capacity < required)
            return fail("get material preview: output buffer too small");
        const auto built = m_MeshRuntimeScene->BuildPreviewMaterialBinding(path);
        if (!built.ok || !built.binding)
            return fail(("get material preview: " + built.error).c_str());
        if (MakeRuntimeContextCurrent() != 0)
            return fail("get material preview: failed to make GL context current");
        std::vector<uint8_t> rgba;
        uint32_t width = 0;
        uint32_t height = 0;
        const bool rendered = m_Application->RenderMaterialPreview(
            *m_RenderContext, built.binding, arg0 / 10.0f, rgba, width, height);
        if (m_GraphicsFactory) m_GraphicsFactory->UncurrentPersistentContext();
        if (!rendered || width == 0 || height == 0 ||
            rgba.size() < static_cast<size_t>(width) * height * 4)
            return fail("get material preview: preview render failed");
        const int32_t pixelBytes = static_cast<int32_t>(width * height * 4);
        const uint64_t frameId = 0;
        std::memcpy(outBuffer + 0, &width, sizeof(int32_t));
        std::memcpy(outBuffer + 4, &height, sizeof(int32_t));
        std::memcpy(outBuffer + 8, &frameId, sizeof(uint64_t));
        std::memcpy(outBuffer + ENGINE_HOST_FRAME_PACKET_HEADER_BYTES,
                    rgba.data(), static_cast<size_t>(pixelBytes));
        return ENGINE_HOST_FRAME_PACKET_HEADER_BYTES + pixelBytes;
    }
    case ENGINE_HOST_OP_GET_LIGHT_PROBE_STATE: {
        const char* path = strArg ? strArg : "";
        uint64_t entityId = 0;
        if (!ParseU64(path, &entityId))
            return fail("get light probe state: strArg must be a decimal scene entity id");
        LightProbeStateV1 state{};
        state.struct_size = sizeof(state);
        state.version = 1;
        if (m_Session && m_Session->GetEditScene()) {
            if (auto* object = FindSceneObjectById(
                    *m_Session->GetEditScene(), entityId)) {
                if (auto* probe =
                        object->GetComponent<Engine::LightProbeComponent>()) {
                    state.enabled = probe->Enabled ? 1u : 0u;
                    state.range = probe->Range;
                }
            }
        }
        if (m_Application)
            state.baked = m_Application->ProductionLightProbeBaked(entityId) ? 1u : 0u;
        std::memcpy(outBuffer, &state, sizeof(state));
        return static_cast<int32_t>(sizeof(state));
    }
    case ENGINE_HOST_OP_GET_NAVMESH_PATH: {
        const std::vector<Engine::Vec3> emptyPath;
        const auto& path = m_Application ? m_Application->ProductionNavMeshPath()
                                        : emptyPath;
        const int32_t count = static_cast<int32_t>(path.size());
        const int32_t required = 8 + count * 12;
        if (capacity < required)
            return fail("get navmesh path: output buffer too small");
        const uint32_t countU = static_cast<uint32_t>(count);
        const uint32_t reserved = 0;
        std::memcpy(outBuffer + 0, &countU, sizeof(countU));
        std::memcpy(outBuffer + 4, &reserved, sizeof(reserved));
        for (int32_t i = 0; i < count; ++i) {
            const float xyz[3] = {path[static_cast<size_t>(i)].x,
                                  path[static_cast<size_t>(i)].y,
                                  path[static_cast<size_t>(i)].z};
            std::memcpy(outBuffer + 8 + static_cast<size_t>(i) * 12, xyz,
                        sizeof(xyz));
        }
        return required;
    }
    case ENGINE_HOST_OP_GET_NAVMESH_STATE: {
        if (capacity < static_cast<int32_t>(sizeof(NavMeshStateV1)))
            return fail("get navmesh state: output buffer too small");
        NavMeshStateV1 state{};
        state.struct_size = sizeof(state);
        state.version = 1;
        if (m_Application) {
            state.built = m_Application->ProductionNavMeshBuilt() ? 1u : 0u;
            state.walkable_cells =
                m_Application->ProductionNavMeshWalkableCells();
            state.path_points = static_cast<uint32_t>(
                m_Application->ProductionNavMeshPath().size());
        }
        std::memcpy(outBuffer, &state, sizeof(state));
        return static_cast<int32_t>(sizeof(state));
    }
    case ENGINE_HOST_OP_GET_SHADOW_STATE: {
        if (capacity < static_cast<int32_t>(sizeof(ShadowStateV1)))
            return fail("get shadow state: output buffer too small");
        ShadowStateV1 state{};
        state.struct_size = sizeof(state);
        state.version = 1;
        if (m_Application) {
            state.enabled = m_Application->ProductionShadowEnabled() ? 1u : 0u;
            state.valid = m_Application->ProductionShadowValid() ? 1u : 0u;
            state.map_size = m_Application->ProductionShadowMapSize();
        }
        std::memcpy(outBuffer, &state, sizeof(state));
        return static_cast<int32_t>(sizeof(state));
    }
    case ENGINE_HOST_OP_GET_OP_CAPABILITIES: {
        if (capacity < static_cast<int32_t>(sizeof(OpCapabilitiesV1)))
            return fail("get op capabilities: output buffer too small");
        OpCapabilitiesV1 caps{};
        caps.struct_size = sizeof(caps);
        caps.version = 1;
        for (int32_t op = 0; op < 256; ++op) {
            if (IsKnownOp(op))
                caps.words[op / 64] |= (1ull << (op % 64));
        }
        std::memcpy(outBuffer, &caps, sizeof(caps));
        return static_cast<int32_t>(sizeof(caps));
    }
    case ENGINE_HOST_OP_GET_ANIMATION_SCRUB_STATE: {
        if (capacity < static_cast<int32_t>(sizeof(AnimationScrubStateV1)))
            return fail("get animation scrub state: output buffer too small");
        AnimationScrubStateV1 state{};
        state.struct_size = sizeof(state);
        state.version = 1;
        state.enabled = m_AnimationScrubEnabled ? 1u : 0u;
        state.time_seconds = m_AnimationScrubTime;
        if (m_Session)
            state.duration_seconds =
                MaxEditSceneAnimationDuration(m_Session->GetEditScene());
        std::memcpy(outBuffer, &state, sizeof(state));
        return static_cast<int32_t>(sizeof(state));
    }
    case ENGINE_HOST_OP_GET_ANIMATION_TRANSPORT_STATE: {
        if (capacity <
            static_cast<int32_t>(sizeof(AnimationTransportStateV1)))
            return fail("get animation transport state: output buffer too small");
        AnimationTransportStateV1 state{};
        state.struct_size = sizeof(state);
        state.version = 1;
        state.playing = m_AnimationTransportPlaying ? 1u : 0u;
        state.loop = m_AnimationTransportLoop ? 1u : 0u;
        state.speed = m_AnimationTransportSpeed;
        state.time_seconds = m_AnimationScrubTime;
        if (m_Session)
            state.duration_seconds =
                MaxEditSceneAnimationDuration(m_Session->GetEditScene());
        std::memcpy(outBuffer, &state, sizeof(state));
        return static_cast<int32_t>(sizeof(state));
    }
    case ENGINE_HOST_OP_GET_ANIMATION_CLIPS: {
        constexpr uint32_t kMaxClipsReturned = 64;
        const int32_t needed = static_cast<int32_t>(
            sizeof(AnimationClipsHeaderV1) +
            kMaxClipsReturned * sizeof(AnimationClipEntryV1));
        if (capacity < needed)
            return fail("get animation clips: output buffer too small");
        uint64_t entityId = 0;
        if (!ParseU64(strArg, &entityId))
            return fail("get animation clips: strArg must be a decimal scene entity id");
        if (!m_Session)
            return fail("get animation clips: no editor session");
        Engine::Scene* scene = m_Session->GetEditScene();
        if (!scene)
            return fail("get animation clips: no edit scene");
        auto* object = FindSceneObjectById(*scene, entityId);
        if (!object)
            return fail("get animation clips: entity not found");
        auto* skin = object->GetComponent<Engine::SkinningComponent>();
        auto* mesh = object->GetComponent<Engine::MeshComponent>();
        const auto* entry =
            (skin && mesh && m_MeshRuntimeScene)
                ? m_MeshRuntimeScene->FindForTesting(mesh->GetMeshGuid())
                : nullptr;
        const uint32_t total =
            entry ? static_cast<uint32_t>(entry->animations.size()) : 0u;
        const uint32_t count = std::min(total, kMaxClipsReturned);
        AnimationClipsHeaderV1 header{};
        header.struct_size = sizeof(header);
        header.version = 1;
        header.count = count;
        header.active_index = 0xFFFFFFFFu;
        if (entry && skin && skin->GetAnimation()) {
            for (uint32_t i = 0; i < total; ++i) {
                if (entry->animations[i] == skin->GetAnimation()) {
                    header.active_index = i < count ? i : 0xFFFFFFFFu;
                    break;
                }
            }
        }
        std::memcpy(outBuffer, &header, sizeof(header));
        for (uint32_t i = 0; i < count; ++i) {
            AnimationClipEntryV1 clipEntry{};
            const std::string& clipName =
                entry->animations[i]->GetName();
            const size_t copyBytes =
                std::min(clipName.size(), sizeof(clipEntry.name) - 1);
            std::memcpy(clipEntry.name, clipName.data(), copyBytes);
            clipEntry.duration_seconds =
                entry->animations[i]->GetDuration();
            std::memcpy(outBuffer + sizeof(header) +
                            i * sizeof(clipEntry),
                        &clipEntry, sizeof(clipEntry));
        }
        return static_cast<int32_t>(sizeof(header) +
                                    count * sizeof(AnimationClipEntryV1));
    }
    case ENGINE_HOST_OP_GET_EDITOR_SCRIPT_RESULT: {
        const int32_t total =
            static_cast<int32_t>(m_EditorScriptResultJson.size());
        if (strArg == nullptr) {
            if (capacity < total)
                return fail("get editor script result: output buffer too small");
            if (total > 0) {
                std::memcpy(outBuffer, m_EditorScriptResultJson.data(),
                            static_cast<size_t>(total));
            }
            return total;
        }
        // Chunked fetch: arg0 is the byte offset; returns the total payload
        // length and copies min(capacity, total - offset) bytes.
        const int32_t offset = arg0 >= 0 ? arg0 : 0;
        if (offset > total)
            return fail("get editor script result: offset out of range");
        const int32_t remaining = total - offset;
        const int32_t copy = std::min(capacity, remaining);
        if (copy > 0) {
            std::memcpy(outBuffer,
                        m_EditorScriptResultJson.data() + offset,
                        static_cast<size_t>(copy));
        }
        return total;
    }
    case ENGINE_HOST_OP_GET_SCENE_PROJECTION_STATE: {
        if (capacity < static_cast<int32_t>(sizeof(SceneProjectionStateV1)))
            return fail("get scene projection state: output buffer too small");
        SceneProjectionStateV1 state{};
        state.struct_size = sizeof(state);
        state.version = 1;
        state.applied_revision = m_Session
            ? m_Session->ProjectionRevision() : 0;
        state.projection_generation = m_Session
            ? m_Session->ProjectionGeneration() : 0;
        state.scene_generation = m_ViewportRuntime.SceneGeneration();
        state.entity_count = m_Session && m_Session->GetEditScene()
            ? static_cast<uint32_t>(m_Session->GetEditScene()->GetTotalObjectCount())
            : 0;
        std::memcpy(outBuffer, &state, sizeof(state));
        return static_cast<int32_t>(sizeof(state));
    }
    case ENGINE_HOST_OP_GET_SKINNING_BONES: {
        // v1.47: the picker's source of truth. Names come from the same
        // SkinningComponent data the weight overlay samples, so an entry can
        // never select a bone the renderer has no weights for. No scene or no
        // skinning yields an empty (length 0) answer, not a placeholder.
        std::string joined;
        if (m_Application) {
            if (Engine::Scene* scene = PresentationScene()) {
                const auto names =
                    m_Application->CollectSkinningBoneNames(*scene);
                for (size_t index = 0; index < names.size(); ++index) {
                    if (index != 0) joined.push_back('\n');
                    joined += names[index];
                }
            }
        }
        return copyString(joined);
    }
    case ENGINE_HOST_OP_GET_GAME_VIEW_FRAME:
        if (arg0 == 1)
            return FetchAsyncGameViewFrame(outBuffer, capacity, result);
        if (arg0 == 2)
            return FetchAsyncGameViewFrame(outBuffer, capacity, result, true);
        return FetchGameViewFrame(outBuffer, capacity, result);
    case ENGINE_HOST_OP_GET_RUNTIME_GAME_CAMERA:
        return FetchRuntimeGameCamera(outBuffer, capacity, result);
    case ENGINE_HOST_OP_GET_TRANSPORT_STATE:
        return FetchTransportState(outBuffer, capacity, result);
    case ENGINE_HOST_OP_GET_COMPONENT_TYPE_AT_BY_ID: {
        uint64_t id = 0;
        if (!ParseU64(strArg ? strArg : "", &id))
            return fail("invalid entity id argument");
        if (!m_Session->GetComponentTypeAtById(id, arg0, &value))
            return fail("get component type by id failed");
        return copyString(value);
    }
    case ENGINE_HOST_OP_GET_COMPONENT_PROPERTY_BY_ID: {
        uint64_t id = 0;
        if (!ParseU64(strArg ? strArg : "", &id))
            return fail("invalid entity id argument");
        if (!m_Session->GetComponentPropertyById(
                id, strArg2 ? strArg2 : "", strArg3 ? strArg3 : "", &value))
            return fail("get component property by id failed");
        return copyString(value);
    }    case ENGINE_HOST_OP_GET_PREFAB_RECONCILIATION_STATUS: {
        uint64_t root = 0;
        if (!ParseU64(strArg ? strArg : "", &root))
            return fail("invalid entity id argument");
        if (!m_Session->GetPrefabReconciliationStatusJson(root, &value))
            return fail("get prefab reconciliation status failed");
        return copyString(value);
    }
    case ENGINE_HOST_OP_PREVIEW_PREFAB_RECONCILIATION: {
        uint64_t root = 0;
        if (!ParseU64(strArg ? strArg : "", &root))
            return fail("invalid entity id argument");
        if (!m_Session->GetPrefabReconciliationPreviewJson(root, &value))
            return fail("preview prefab reconciliation failed");
        return copyString(value);
    }
    case ENGINE_HOST_OP_GET_PRESENTATION_FRAME:
        if (arg0 == 1)
            return FetchViewportDepthRegion(strArg, outBuffer, capacity, result);
        if (arg0 == 2)
            return FetchAsyncPresentationFrame(outBuffer, capacity, result);
        if (arg0 == 3)
            return FetchAsyncPresentationFrame(outBuffer, capacity, result, true);
        return FetchPresentationFrame(outBuffer, capacity, result);
    case ENGINE_HOST_OP_PICK:
        // HRC-3 D3：typed pick 结果**只**能经 EngineHost_Fetch 取回。
        // 同一个 op 值在 Dispatch 上是"提交请求"，在这里是"取回结果" ——
        // 因此结果读取不可能误走普通 Dispatch 执行路径。
        return FetchPickResult(outBuffer, capacity, result);
    case ENGINE_HOST_OP_FETCH_VIEWPORT_REGION_PICK_RESULT:
        return FetchRegionPickResult(outBuffer, capacity, result);
    case ENGINE_HOST_OP_GET_ENTITY_NAME:
        if (!m_Session->GetEntityName(arg0, &value)) return fail("get entity name failed");
        return copyString(value);
    case ENGINE_HOST_OP_GET_ASSET_PATH:
        if (!m_Session->GetAssetPath(arg0, &value)) return fail("get asset path failed");
        return copyString(value);
    case ENGINE_HOST_OP_GET_ASSET_GUID:
        if (!m_Session->GetAssetGuid(arg0, &value)) return fail("get asset guid failed");
        return copyString(value);
    case ENGINE_HOST_OP_GET_MATERIAL_JSON:
        if (!m_Session->GetMaterialJson(arg0, &value)) return fail("get material json failed");
        return copyString(value);
    case ENGINE_HOST_OP_GET_ASSET_DEPENDENCIES:
        if (!m_Session->GetAssetDependencies(arg0, &value))
            return fail("get asset dependencies failed");
        return copyString(value);
    case ENGINE_HOST_OP_GET_ENTITY_SPRITE:
        if (!m_Session->GetEntitySprite(arg0, &value)) return fail("get entity sprite failed");
        return copyString(value);
    case ENGINE_HOST_OP_GET_ENTITY_SCRIPT:
        if (!m_Session->GetEntityScript(arg0, &value)) return fail("get entity script failed");
        return copyString(value);
    case ENGINE_HOST_OP_GET_ENTITY_SCENE_ID: {
        if (capacity < static_cast<int32_t>(sizeof(uint64_t))) return fail("entity id buffer too small");
        uint64_t id = 0;
        if (arg0 == -1) {
            uint64_t objectId = 0;
            if (!ParseU64(strArg, &objectId) || objectId == 0 ||
                objectId > std::numeric_limits<uint32_t>::max())
                return fail("invalid object id argument");
            id = ResolveSceneEntityIdForObjectId(
                static_cast<uint32_t>(objectId));
        } else {
            id = m_Session->GetEntitySceneId(arg0);
        }
        if (id == 0) return fail("get entity scene id failed");
        std::memcpy(outBuffer, &id, sizeof(id));
        return static_cast<int32_t>(sizeof(id));
    }
    case ENGINE_HOST_OP_GET_LAST_DUPLICATED_ENTITY_ID: {
        if (capacity < static_cast<int32_t>(sizeof(uint64_t)))
            return fail("duplicated entity id buffer too small");
        const uint64_t id = m_LastDuplicatedEntityId.load();
        if (id == 0) return fail("no duplicated entity");
        std::memcpy(outBuffer, &id, sizeof(id));
        return static_cast<int32_t>(sizeof(id));
    }
    case ENGINE_HOST_OP_GET_LAST_INSTANTIATED_ENTITY_ID: {
        if (capacity < static_cast<int32_t>(sizeof(uint64_t)))
            return fail("instantiated entity id buffer too small");
        const uint64_t id = m_LastInstantiatedEntityId.load();
        if (id == 0) return fail("no instantiated entity");
        std::memcpy(outBuffer, &id, sizeof(id));
        return static_cast<int32_t>(sizeof(id));
    }

    case ENGINE_HOST_OP_GET_PREFAB_INSTANCE_JSON: {
        uint64_t id = 0;
        if (!ParseU64(strArg, &id)) return fail("invalid entity id argument");
        std::string value;
        if (!m_Session->GetPrefabInstanceJsonForEntity(id, &value))
            return fail("get prefab instance json failed");
        return copyString(value);
    }
    case ENGINE_HOST_OP_GET_ENTITY_PARENT_ID: {
        uint64_t id = 0;
        if (!ParseU64(strArg, &id)) return fail("invalid parent id argument");
        if (capacity < static_cast<int32_t>(sizeof(uint64_t))) return fail("parent id buffer too small");
        const uint64_t parent = m_Session->GetEntityParentId(id);
        std::memcpy(outBuffer, &parent, sizeof(parent));
        return static_cast<int32_t>(sizeof(parent));
    }
    case ENGINE_HOST_OP_GET_ENTITY_CHILD_ID: {
        uint64_t parent = 0;
        if (!ParseU64(strArg, &parent)) return fail("invalid child parent argument");
        if (capacity < static_cast<int32_t>(sizeof(uint64_t))) return fail("child id buffer too small");
        const uint64_t child = m_Session->GetEntityChildId(parent, arg0);
        if (child == 0) return fail("get entity child id failed");
        std::memcpy(outBuffer, &child, sizeof(child));
        return static_cast<int32_t>(sizeof(child));
    }
    case ENGINE_HOST_OP_GET_ENTITY_NAME_BY_ID: {
        uint64_t id = 0;
        if (!ParseU64(strArg, &id)) return fail("invalid entity id argument");
        if (!m_Session->GetEntityNameById(id, &value)) return fail("get entity name by id failed");
        return copyString(value);
    }
    case ENGINE_HOST_OP_GET_COMPONENT_PROPERTY: {
        if (!m_Session->GetComponentProperty(arg0,
                                             strArg ? strArg : "",
                                             strArg2 ? strArg2 : "",
                                             &value)) {
            return fail("get component property failed");
        }
        return copyString(value);
    }
    case ENGINE_HOST_OP_SCRIPT_READ:
        if (!m_Session->ScriptRead(arg0, &value)) return fail("script read failed");
        return copyString(value);
    case ENGINE_HOST_OP_GET_WARNINGS:
        return copyString(m_Session->GetWarnings());
    case ENGINE_HOST_OP_GET_ENTITY_TRANSFORM: {
        if (capacity < static_cast<int32_t>(sizeof(float) * 9)) {
            if (result) FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                                         ENGINE_HOST_STAGE_EDIT,
                                         "get entity transform needs a 36-byte buffer");
            return -1;
        }
        float transform[9] = {};
        if (!m_Session->GetEntityTransform(arg0, transform))
            return fail("get entity transform failed");
        std::memcpy(outBuffer, transform, sizeof(transform));
        return static_cast<int32_t>(sizeof(transform));
    }
    case ENGINE_HOST_OP_GET_ENTITY_TRANSFORM_BY_ID: {
        if (capacity < static_cast<int32_t>(sizeof(float) * 9)) {
            if (result) FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                                         ENGINE_HOST_STAGE_EDIT,
                                         "get entity transform needs a 36-byte buffer");
            return -1;
        }
        uint64_t id = 0;
        if (!ParseU64(strArg, &id)) return fail("invalid entity id argument");
        float transform[9] = {};
        if (!m_Session->GetEntityTransformById(id, transform))
            return fail("get entity transform by id failed");
        std::memcpy(outBuffer, transform, sizeof(transform));
        return static_cast<int32_t>(sizeof(transform));
    }
    case ENGINE_HOST_OP_GET_EDITOR_VIEW_PROJECTION: {
        if (capacity < static_cast<int32_t>(sizeof(float) * 16)) {
            if (result) FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                                         ENGINE_HOST_STAGE_EDIT,
                                         "get editor camera needs a 64-byte buffer");
            return -1;
        }
        float viewProj[16] = {};
        // v1.34: arg0 selects a multi-pane slot. Slot 1 keeps the live editor
        // camera; slots 2..N report their own camera with pane-sized aspect.
        // Single layout ignores arg0 and keeps the historical op output.
        const int32_t layout = m_ViewportLayout.load();
        const int32_t slot = (arg0 >= 1 && arg0 <= ENGINE_HOST_VIEWPORT_SLOT_COUNT)
                                 ? arg0 : 1;
        if (layout != ENGINE_HOST_VIEWPORT_LAYOUT_SINGLE && slot > 1 &&
            slot <= PaneSlotCount(layout)) {
            Engine::EditorCamera* slotCamera = ResolveSlotCamera(slot);
            if (!slotCamera) return fail("get viewport camera failed");
            int32_t rectX = 0;
            int32_t rectY = 0;
            int32_t rectWidth = 0;
            int32_t rectHeight = 0;
            PaneRect(slot, layout, PresentationTargetWidth(),
                     PresentationTargetHeight(), &rectX, &rectY, &rectWidth,
                     &rectHeight);
            slotCamera->SetViewportSize(static_cast<float>(rectWidth),
                                        static_cast<float>(rectHeight));
            slotCamera->OnUpdate(0.0f);
            std::memcpy(viewProj, slotCamera->GetViewProjectionMatrixPtr(),
                        sizeof(viewProj));
        } else {
            if (!m_Session->GetEditorViewProjection(viewProj))
                return fail("get editor camera failed");
        }
        std::memcpy(outBuffer, viewProj, sizeof(viewProj));
        return static_cast<int32_t>(sizeof(viewProj));
    }
    case ENGINE_HOST_OP_GET_ENTITY_POSITION: {
        if (capacity < static_cast<int32_t>(sizeof(float) * 3)) {
            if (result) {
                FillRejectedResult(result,
                                   ENGINE_HOST_STATUS_INVALID_STATE,
                                   ENGINE_HOST_STAGE_EDIT,
                                   "get entity position needs a 12-byte buffer");
            }
            return -1;
        }
        float position[3] = {0.0f, 0.0f, 0.0f};
        if (!m_Session->GetEntityPosition(arg0, position)) {
            return fail("get entity position failed");
        }
        std::memcpy(outBuffer, position, sizeof(position));
        return static_cast<int32_t>(sizeof(position));
    }
    default:
        if (result) {
            FillRejectedResult(result,
                               ENGINE_HOST_STATUS_INVALID_STATE,
                               ENGINE_HOST_STAGE_EDIT,
                               "operation is not a fetch op");
        }
        return -1;
    }
}

int32_t EngineHost::Dispatch(int32_t op,
                             int32_t arg0,
                             int32_t arg1,
                             const char* strArg,
                             const char* strArg2,
                             const char* strArg3,
                             const float* floatArg,
                             RuntimeResult* result) {
    if (!result) return -1;
    const std::string text = strArg ? strArg : "";
      if (!IsKnownOp(op)) {
          FillRejectedResult(result,
                             ENGINE_HOST_STATUS_INVALID_STATE,
                             ENGINE_HOST_STAGE_EDIT,
                             "unknown editor op");
          return -1;
      }
      // HRC-3 P2：Fetch-only op 不得经 Dispatch 进入 pending-edit 队列。
      if (IsFetchOnlyOp(op)) {
          FillRejectedResult(result,
                             ENGINE_HOST_STATUS_INVALID_STATE,
                             ENGINE_HOST_STAGE_EDIT,
                             "operation is fetch-only; use EngineHost_Fetch");
          return -1;
      }
      // Slice E：viewport 尺寸只登记，不进 pending-edit 队列、不做 GL。
      // 位置必须在这里：RequiresGraphicsContext 之后会把 op 路由进 pending-edit。
      if (op == ENGINE_HOST_OP_SET_VIEWPORT_SIZE) {
          return EnqueueViewportResize(floatArg, result);
      }
      if (op == ENGINE_HOST_OP_SET_CAMERA_INPUT) {
          return EnqueueCameraInput(floatArg, arg0, arg1, strArg, result);
      }
      if (op == ENGINE_HOST_OP_APPLY_SCENE_PROJECTION) {
          return EnqueueProjectionEdit(text, result);
      }
      // v1.65 additive: custom extension gizmo presentation state.
      if (op == ENGINE_HOST_OP_SET_CUSTOM_GIZMO) {
          return Submit([this, arg0, text, result]() {
              auto reject = [&](const char* diagnostic) {
                  FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                                     ENGINE_HOST_STAGE_EDIT, diagnostic);
                  return -1;
              };
              if (!m_Application)
                  return reject("set custom gizmo: runtime unavailable");
              if (arg0 != 0 && arg0 != 1)
                  return reject("set custom gizmo: flag must be 0 or 1");
              Engine::Editor::ScreenGizmoCustomGizmo custom;
              if (arg0 == 1) {
                  if (text.empty() || text.size() > 512 * 1024)
                      return reject("set custom gizmo: payload missing or oversized");
                  nlohmann::json payload;
                  try {
                      payload = nlohmann::json::parse(text);
                  } catch (...) {
                      return reject("set custom gizmo: invalid JSON payload");
                  }
                  if (!payload.is_object())
                      return reject("set custom gizmo: payload must be an object");
                  const auto parseVec3 = [](const nlohmann::json& value,
                                            Engine::Vec3& out) {
                      if (!value.is_array() || value.size() != 3)
                          return false;
                      double c[3]{};
                      for (size_t i = 0; i < 3; ++i) {
                          if (!value[i].is_number()) return false;
                          c[i] = value[i].get<double>();
                          if (!std::isfinite(c[i])) return false;
                      }
                      out = Engine::Vec3(static_cast<float>(c[0]),
                                         static_cast<float>(c[1]),
                                         static_cast<float>(c[2]));
                      return true;
                  };
                  if (payload.contains("pivot")) {
                      if (!parseVec3(payload["pivot"], custom.pivot))
                          return reject("set custom gizmo: invalid pivot");
                      custom.hasPivot = true;
                  }
                  if (payload.contains("activeId")) {
                      if (!payload["activeId"].is_number_integer())
                          return reject("set custom gizmo: activeId must be an integer");
                      const int64_t id = payload["activeId"].get<int64_t>();
                      if (id < std::numeric_limits<int32_t>::min() ||
                          id > std::numeric_limits<int32_t>::max())
                          return reject("set custom gizmo: activeId out of range");
                      custom.activeId = static_cast<int32_t>(id);
                  }
                  if (!payload.contains("segments") ||
                      !payload["segments"].is_array())
                      return reject("set custom gizmo: segments must be an array");
                  const auto& segments = payload["segments"];
                  if (segments.empty() || segments.size() > 128)
                      return reject("set custom gizmo: segment count out of range");
                  custom.segments.reserve(segments.size());
                  for (size_t i = 0; i < segments.size(); ++i) {
                      const auto& entry = segments[i];
                      if (!entry.is_object() || !entry.contains("from") ||
                          !entry.contains("to"))
                          return reject("set custom gizmo: malformed segment");
                      Engine::Editor::ScreenGizmoCustomSegment segment;
                      if (!parseVec3(entry["from"], segment.from) ||
                          !parseVec3(entry["to"], segment.to))
                          return reject("set custom gizmo: invalid segment endpoint");
                      if (entry.contains("color")) {
                          const auto& color = entry["color"];
                          if (!color.is_array() ||
                              (color.size() != 3 && color.size() != 4))
                              return reject("set custom gizmo: color must have 3 or 4 components");
                          float rgba[4] = {1.0f, 1.0f, 1.0f, 1.0f};
                          for (size_t c = 0; c < color.size(); ++c) {
                              if (!color[c].is_number())
                                  return reject("set custom gizmo: invalid color component");
                              const double value = color[c].get<double>();
                              if (!std::isfinite(value) || value < 0.0 ||
                                  value > 1.0)
                                  return reject("set custom gizmo: color outside [0,1]");
                              rgba[c] = static_cast<float>(value);
                          }
                          segment.color = Engine::Vec4(rgba[0], rgba[1], rgba[2], rgba[3]);
                      }
                      if (entry.contains("id")) {
                          if (!entry["id"].is_number_integer())
                              return reject("set custom gizmo: segment id must be an integer");
                          const int64_t id = entry["id"].get<int64_t>();
                          if (id < std::numeric_limits<int32_t>::min() ||
                              id > std::numeric_limits<int32_t>::max())
                              return reject("set custom gizmo: segment id out of range");
                          segment.id = static_cast<int32_t>(id);
                      } else {
                          segment.id = static_cast<int32_t>(i);
                      }
                      custom.segments.push_back(std::move(segment));
                  }
                  custom.enabled = true;
              }
              {
                  std::lock_guard<std::mutex> lock(m_Mutex);
                  m_ProductionCustomGizmo = custom;
              }
              m_Application->SetProductionCustomGizmo(custom);
              if (result) {
                  SetResult(result, ENGINE_HOST_STATUS_SUCCESS,
                            ENGINE_HOST_STAGE_EDIT, 0, nullptr, m_State.load());
              }
              return 0;
          }, result, ENGINE_HOST_STAGE_EDIT);
      }
      // v1.30 additive: presentation surface configuration is independent of
      // an editor session, so it must bypass RequireSessionForEdit.
      if (op == ENGINE_HOST_OP_SET_PRESENTATION_SURFACE) {
          return Submit([this, arg0, text, floatArg, result] {
              uint64_t hwnd = 0;
              if (!ParseU64(text.c_str(), &hwnd)) {
                  FillRejectedResult(result,
                      ENGINE_HOST_STATUS_INVALID_STATE,
                      ENGINE_HOST_STAGE_ENGINE_SUBSYSTEM,
                      "set presentation surface: invalid HWND");
                  return -1;
              }
              uint32_t width = 0, height = 0;
              if (floatArg && std::isfinite(floatArg[0]) && std::isfinite(floatArg[1])
                  && floatArg[0] > 0.0f && floatArg[1] > 0.0f) {
                  width = static_cast<uint32_t>(std::lround(floatArg[0]));
                  height = static_cast<uint32_t>(std::lround(floatArg[1]));
              }
              return ConfigurePresentationSurface(arg0, hwnd, width, height, result);
          }, result, ENGINE_HOST_STAGE_ENGINE_SUBSYSTEM);
      }
      if (RequiresGraphicsContext(op)) {
        // HRC-3 D3：pick 走专用入口，capacity=1 的 busy 判定必须发生在入队**之前**。
        if (op == ENGINE_HOST_OP_PICK) {
            const float* xy = floatArg;
            if (!xy) {
                FillRejectedResult(result,
                                   ENGINE_HOST_STATUS_INVALID_STATE,
                                   ENGINE_HOST_STAGE_EDIT,
                                   "pick requires floatArg = [x, y]");
                return -1;
            }
            if (arg0 == ENGINE_HOST_PICK_ARG_REGION ||
                arg0 == ENGINE_HOST_PICK_ARG_CIRCLE ||
                arg0 == ENGINE_HOST_PICK_ARG_POLYGON) {
                return EnqueueRegionPickRequest(xy, arg0, strArg, result);
            }
            return EnqueuePickRequest(xy[0], xy[1], result);
        }
        return EnqueuePendingEdit(op, arg0, arg1, result);
    }
    return Submit([this, op, arg0, arg1, strArg, strArg2, strArg3, floatArg,
                   result]() {
        if (!RequireSessionForEdit(result)) return -1;
        const int32_t code = ExecuteSessionOp(op,
                                              arg0,
                                              arg1,
                                              strArg,
                                              strArg2,
                                              strArg3,
                                              floatArg,
                                              result);
        if (result && code >= 0) {
            SetResult(result,
                      ENGINE_HOST_STATUS_SUCCESS,
                      ENGINE_HOST_STAGE_EDIT,
                      0,
                      nullptr,
                      m_State.load());
            result->state_after = code;
        }
        return code;
    }, result, ENGINE_HOST_STAGE_EDIT);
}

// ================================================================
// HRC-3 P2：presentation frame 的原子 fetch。
//
// 由 Fetch() 的 Submit 调用 ⇒ **必定在 runtime 线程**执行。
// frame_id 与像素在**同一次 Submit** 内取得（帧只在同一 runtime 线程的 frame 命令里
// 前进，命令队列串行化 ⇒ 两者不可能来自不同帧）。
// GL 读回在该线程内显式 make-current / uncurrent，帧边界 `graphicsCurrent==0` 不变量保持。
// 静态容量：尺寸编译期固定，不协商、不分配。
// 无新帧：返回 0、状态 = NO_NEW_FRAME，且**一个字节都不写**（不静默重发旧像素）。
// ================================================================
int32_t EngineHost::FetchPickResult(uint8_t* outBuffer, int32_t capacity,
                                    RuntimeResult* result) {
    auto rejectAt = [&](int32_t status, int32_t stage,
                        const char* diagnostic) -> int32_t {
        if (result) {
            FillRejectedResult(result, status, stage, diagnostic);
        }
        return -1;
    };

    if (capacity < ENGINE_HOST_PICK_RESULT_PACKET_BYTES) {
        return rejectAt(ENGINE_HOST_STATUS_INVALID_STATE,
                        ENGINE_HOST_STAGE_EDIT,
                        "output buffer is smaller than the pick packet requires");
    }

    PickResultPacket packet{};
    // D3-H8：state decision 在锁内完成，rejection mutation 一律在**解锁之后**。
    //
    // 原因（D3-H7 定位）：`FillRejectedResult` 会经 `ResetResult` / `SetDiagnostic`
    // 再次 acquire `m_Mutex`。若在持有 `m_Mutex` 时调用它，就是对非递归
    // `std::mutex` 的同线程重入（UB / 自死锁）—— pre-service `Fetch(PICK)`
    // 正是因此在 servicing frame 之前就崩掉，frame 2 永远到不了
    // `DrainPendingEdits`。
    //
    // 不变量：**持有 m_Mutex 的函数不得调用任何可能 acquire 同一 mutex 的函数。**
    // 绝不用 recursive_mutex 掩盖该重叠所有权边界。
    int32_t rejectStatus = 0;
    int32_t rejectStage = 0;
    const char* rejectDiagnostic = nullptr;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        // D3-H8-2：invalidated 必须**先于** present 判定。
        // InvalidatePickResult 刻意保留 m_PickResultPresent（用它区分
        // 「被 teardown 作废」与「本来就没有」），若先查 present，
        // 已产出但未取走的旧结果会抢先命中，invalidated 分支**永远不可达** ——
        // 表现为 Stop 之后 Fetch 仍成功返回旧结果。
        if (m_PickResultInvalidated) {
            rejectStatus = ENGINE_HOST_STATUS_INVALID_STATE;
            rejectStage = ENGINE_HOST_STAGE_SHUTDOWN;
            rejectDiagnostic = "pick result was invalidated by teardown";
        } else if (m_PickResultPresent && !m_PickResultFetched) {
            packet = m_PickResult;
            m_PickResultFetched = true;   // 消费后不再 outstanding
            // D3-H8-1：消费即释放 capacity，使下一个 request 可以被受理。
            m_PickOutstandingRequestId = 0;
        } else {
            // 请求已受理但**尚未产出结果**：只观察、不消费、不作废 outstanding。
            rejectStatus = ENGINE_HOST_STATUS_INVALID_STATE;
            rejectStage = ENGINE_HOST_STAGE_EDIT;
            rejectDiagnostic = "no outstanding pick result to fetch";
        }
    }

    if (rejectStatus != 0) {
        return rejectAt(rejectStatus, rejectStage, rejectDiagnostic);
    }

    if (outBuffer) {
        std::memcpy(outBuffer, &packet, sizeof(packet));
    }
    if (result) {
        SetResult(result, ENGINE_HOST_STATUS_SUCCESS, ENGINE_HOST_STAGE_EDIT, 0,
                  nullptr, m_State.load());
        result->frame_id = packet.frame_id;
        result->operation_id = packet.request_id;
    }
    return 0;
}

int32_t EngineHost::FetchRegionPickResult(uint8_t* outBuffer, int32_t capacity,
                                          RuntimeResult* result) {
    auto rejectAt = [&](int32_t status, int32_t stage,
                        const char* diagnostic) -> int32_t {
        if (result) {
            FillRejectedResult(result, status, stage, diagnostic);
        }
        return -1;
    };

    if (capacity < ENGINE_HOST_REGION_PICK_HEADER_BYTES) {
        return rejectAt(ENGINE_HOST_STATUS_INVALID_STATE,
                        ENGINE_HOST_STAGE_EDIT,
                        "output buffer is smaller than the region header");
    }

    RegionPickResultHeader header{};
    std::vector<uint64_t> entities;
    bool consume = false;
    int32_t rejectStatus = 0;
    int32_t rejectStage = 0;
    const char* rejectDiagnostic = nullptr;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_RegionPickInvalidated) {
            rejectStatus = ENGINE_HOST_STATUS_INVALID_STATE;
            rejectStage = ENGINE_HOST_STAGE_SHUTDOWN;
            rejectDiagnostic = "region pick result was invalidated by teardown";
        } else if (m_RegionPickResult.present && !m_RegionPickResult.fetched) {
            header = m_RegionPickResult.header;
            const uint32_t total = static_cast<uint32_t>(
                m_RegionPickResult.entities.size());
            header.total_count = total;
            if (header.status == ENGINE_HOST_REGION_PICK_OVERFLOW) {
                header.written_count = 0;
                consume = true;
            } else {
                const bool fullCapacity =
                    total <= ENGINE_HOST_REGION_PICK_MAX_ENTITIES &&
                    capacity >= ENGINE_HOST_REGION_PICK_HEADER_BYTES +
                        static_cast<int32_t>(total * sizeof(RegionPickEntity));
                if (fullCapacity) {
                    entities = m_RegionPickResult.entities;
                    header.written_count = total;
                    consume = true;
                } else {
                    header.written_count = 0;
                }
            }
        } else {
            rejectStatus = ENGINE_HOST_STATUS_INVALID_STATE;
            rejectStage = ENGINE_HOST_STAGE_EDIT;
            rejectDiagnostic = "no outstanding region pick result to fetch";
        }
        if (consume) {
            m_RegionPickResult.fetched = true;
            m_PickOutstandingRequestId = 0;
        }
    }

    if (rejectStatus != 0) {
        return rejectAt(rejectStatus, rejectStage, rejectDiagnostic);
    }
    std::memcpy(outBuffer, &header, sizeof(header));
    if (!entities.empty()) {
        std::memcpy(outBuffer + sizeof(header), entities.data(),
                    entities.size() * sizeof(RegionPickEntity));
    }
    if (result) {
        SetResult(result, ENGINE_HOST_STATUS_SUCCESS, ENGINE_HOST_STAGE_EDIT, 0,
                  nullptr, m_State.load());
        result->frame_id = header.frame_id;
        result->operation_id = header.request_sequence;
    }
    return static_cast<int32_t>(sizeof(header) +
                                entities.size() * sizeof(RegionPickEntity));
}

int32_t EngineHost::FetchPresentationFrame(uint8_t* outBuffer, int32_t capacity,
                                           RuntimeResult* result) {
    auto reject = [&](const char* diagnostic) -> int32_t {
        if (result) {
            FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                               ENGINE_HOST_STAGE_EDIT, diagnostic);
        }
        return -1;
    };

    if (!m_PresentationFbo || !m_GraphicsFactory || !m_RenderContext) {
        return reject("presentation target is not available; open a project first");
    }
    // Slice E：重建失败后 target 无效 ⇒ **不发布任何帧**。
    // 这里返回"没有新帧"（而不是错误），让 UI 安静地保留最后一张 bitmap
    // （E-C6d），而不是每帧抛一次异常。
    if (!m_PresentationTargetValid.load() || !m_PresentationFbo->IsValid()) {
        if (result) {
            SetResult(result, ENGINE_HOST_STATUS_NO_NEW_FRAME, ENGINE_HOST_STAGE_EDIT,
                      0, nullptr, m_State.load());
        }
        return 0;   // 明确"没有新帧"；不写任何字节
    }
    const int32_t width = static_cast<int32_t>(m_PresentationFbo->GetWidth());
    const int32_t height = static_cast<int32_t>(m_PresentationFbo->GetHeight());
    // P1.3：容量按运行时尺寸算。presentation target 现在可 resize（P1.2），
    // 固定 800x600 不再是每帧必须满足的不变量 -- 旧的"尺寸必须等于编译期常量"
    // 判定会把所有非默认尺寸的帧都误判成"装不下"，让 resize 形同虚设。
    const int64_t required64 = editor_bridge::PresentationTargetPolicy::RequiredPacketBytes(
        width, height, ENGINE_HOST_FRAME_PACKET_HEADER_BYTES);
    if (required64 <= 0) {
        return reject("presentation target has invalid dimensions");
    }
    const int32_t required = static_cast<int32_t>(required64);
    if (capacity < required) {
        return reject("output buffer is smaller than the frame packet requires");
    }

    // ── 无新帧判定（与读回在同一 runtime 线程内）──
    const uint64_t currentFrame = m_FrameId.load();
    if (currentFrame == 0 || currentFrame == m_LastFetchedFrameId.load()) {
        if (result) {
            SetResult(result, ENGINE_HOST_STATUS_NO_NEW_FRAME, ENGINE_HOST_STAGE_EDIT,
                      0, nullptr, m_State.load());
        }
        return 0;   // 明确"没有新帧"；不写任何字节
    }

    if (MakeRuntimeContextCurrent() != 0) {
        return reject("failed to make the runtime GL context current for frame readback");
    }
    auto& gl = m_GraphicsFactory->GetGLContext();
    m_PresentationFbo->Bind();
    gl.ReadBuffer(GL_COLOR_ATTACHMENT0);
    gl.ReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE,
                  outBuffer + ENGINE_HOST_FRAME_PACKET_HEADER_BYTES);
    const GLenum glError = gl.GetError();
    m_PresentationFbo->Unbind();
    m_GraphicsFactory->UncurrentPersistentContext();
    if (glError != GL_NO_ERROR) {
        return reject("presentation frame readback produced a GL error");
    }

    // header 与像素同属这一次 fetch
    std::memcpy(outBuffer + 0, &width, sizeof(int32_t));
    std::memcpy(outBuffer + 4, &height, sizeof(int32_t));
    std::memcpy(outBuffer + 8, &currentFrame, sizeof(uint64_t));
    m_LastFetchedFrameId.store(currentFrame);
    return required;
}

void EngineHost::ResetAsyncReadbackPool(AsyncReadbackPool& pool,
                                        bool deleteObjects) {
    if (m_GraphicsFactory) {
        auto& gl = m_GraphicsFactory->GetGLContext();
        for (uint32_t i = 0; i < AsyncReadbackPool::kSlotCount; ++i) {
            auto& slot = pool.slots[i];
            if (slot.fence) {
                gl.DeleteSync(static_cast<GLsync>(slot.fence));
                slot.fence = nullptr;
            }
            if (deleteObjects && slot.pbo != 0) {
                gl.DeleteBuffers(1, &slot.pbo);
                slot.pbo = 0;
            }
            slot.pboBytes = 0;
            slot.frameId = 0;
            slot.width = 0;
            slot.height = 0;
            slot.startSequence = 0;
            slot.inFlight = false;
            slot.ready = false;
        }
    } else {
        // No GL owner: never touch GL names, only the CPU bookkeeping.
        for (uint32_t i = 0; i < AsyncReadbackPool::kSlotCount; ++i) {
            auto& slot = pool.slots[i];
            slot.fence = nullptr;
            if (deleteObjects) slot.pbo = 0;
            slot.pboBytes = 0;
            slot.frameId = 0;
            slot.width = 0;
            slot.height = 0;
            slot.startSequence = 0;
            slot.inFlight = false;
            slot.ready = false;
        }
    }
    pool.nextSlot = 0;
    pool.sequence = 0;
    pool.inFlightCount = 0;
    pool.lastStartedFrameId = 0;
}

void EngineHost::CancelAsyncPresentationReadback(bool deleteObjects) {
    ResetAsyncReadbackPool(m_AsyncReadback, deleteObjects);
}

void EngineHost::CancelAsyncGameViewReadback(bool deleteObjects) {
    ResetAsyncReadbackPool(m_GameViewAsyncReadback, deleteObjects);
}

void EngineHost::PromoteAsyncReadbackSlots(AsyncReadbackPool& pool,
                                           bool& failed) {
    if (!m_GraphicsFactory) return;
    auto& gl = m_GraphicsFactory->GetGLContext();
    for (uint32_t i = 0; i < AsyncReadbackPool::kSlotCount; ++i) {
        auto& slot = pool.slots[i];
        if (!slot.inFlight) continue;
        const GLenum wait =
            gl.ClientWaitSync(static_cast<GLsync>(slot.fence), 0, 0);
        if (wait == GL_ALREADY_SIGNALED || wait == GL_CONDITION_SATISFIED) {
            gl.DeleteSync(static_cast<GLsync>(slot.fence));
            slot.fence = nullptr;
            slot.inFlight = false;
            slot.ready = true;
            if (pool.inFlightCount > 0) --pool.inFlightCount;
        } else if (wait == GL_WAIT_FAILED) {
            gl.DeleteSync(static_cast<GLsync>(slot.fence));
            slot.fence = nullptr;
            slot.inFlight = false;
            slot.ready = false;
            slot.frameId = 0;
            slot.width = 0;
            slot.height = 0;
            if (pool.inFlightCount > 0) --pool.inFlightCount;
            failed = true;
        }
    }
}

int32_t EngineHost::BeginAsyncReadback(AsyncReadbackPool& pool,
                                       Engine::OpenGLFramebuffer& target,
                                       uint64_t frameId) {
    if (!m_GraphicsFactory) return -1;
    auto& gl = m_GraphicsFactory->GetGLContext();
    const int32_t width = static_cast<int32_t>(target.GetWidth());
    const int32_t height = static_cast<int32_t>(target.GetHeight());
    if (width <= 0 || height <= 0) return -1;
    const int64_t bytes =
        static_cast<int64_t>(width) * height * 4;
    if (bytes > static_cast<int64_t>(ENGINE_HOST_FRAME_PACKET_BYTES)) return -1;

    // Reclaim occasional ready slots the consumer let rot; the ring is only
    // about smoothing consecutive frames, not unbounded buffering.
    AsyncReadbackSlot* slot = nullptr;
    for (uint32_t attempt = 0; attempt < AsyncReadbackPool::kSlotCount; ++attempt) {
        const uint32_t index =
            (pool.nextSlot + attempt) % AsyncReadbackPool::kSlotCount;
        auto& candidate = pool.slots[index];
        if (!candidate.inFlight && !candidate.ready) {
            slot = &candidate;
            slot->startSequence = ++pool.sequence;
            pool.nextSlot = (index + 1) % AsyncReadbackPool::kSlotCount;
            break;
        }
    }
    if (!slot) {
        // Every slot is still queued or unconsumed: drop this frame rather
        // than overwrite a copy the consumer has not taken. The consumer still
        // receives a coherent, older packet and the FrameId stays monotonic.
        return 0;
    }

    if (slot->pbo == 0) gl.GenBuffers(1, &slot->pbo);
    gl.BindBuffer(GL_PIXEL_PACK_BUFFER, slot->pbo);
    // Orphan-and-copy: re-specifying the store never waits for a previous
    // reader, which is what lets the DMA overlap the next frame's render.
    gl.BufferData(GL_PIXEL_PACK_BUFFER, static_cast<GLsizeiptr>(bytes),
                  nullptr, GL_STREAM_READ);
    target.Bind();
    gl.ReadBuffer(GL_COLOR_ATTACHMENT0);
    gl.ReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    target.Unbind();
    gl.BindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    void* fence = gl.FenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    gl.Flush();
    if (!fence) {
        slot->pboBytes = 0;
        slot->frameId = 0;
        return -1;
    }
    slot->fence = fence;
    slot->pboBytes = bytes;
    slot->frameId = frameId;
    slot->width = width;
    slot->height = height;
    slot->inFlight = true;
    slot->ready = false;
    ++pool.inFlightCount;
    pool.lastStartedFrameId = frameId;
    return 0;
}

void EngineHost::CopyReadbackRows(const uint8_t* source, uint8_t* destination,
                                  int32_t width, int32_t height,
                                  bool topLeft) {
    if (!source || !destination || width <= 0 || height <= 0) return;
    const size_t rowBytes = static_cast<size_t>(width) * 4;
    if (!topLeft) {
        std::memcpy(destination, source,
                    rowBytes * static_cast<size_t>(height));
        return;
    }
    // v1.36: the packet is already in Avalonia top-left order, so the managed
    // presenter can copy it straight into the bitmap without a second full-
    // frame reorder pass.
    for (int32_t y = 0; y < height; ++y) {
        std::memcpy(destination + rowBytes * static_cast<size_t>(y),
                    source + rowBytes *
                        static_cast<size_t>(height - 1 - y),
                    rowBytes);
    }
}

int32_t EngineHost::FetchAsyncPooledFrame(AsyncReadbackPool& pool,
                                          std::atomic<uint64_t>& lastFetchedFrameId,
                                          Engine::OpenGLFramebuffer* lazyTarget,
                                          uint64_t currentFrameId,
                                          uint8_t* outBuffer,
                                          int32_t capacity,
                                          RuntimeResult* result,
                                          bool topLeft) {
    auto reject = [&](const char* diagnostic) -> int32_t {
        if (result) {
            FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                                ENGINE_HOST_STAGE_EDIT, diagnostic);
        }
        return -1;
    };
    auto pending = [&]() -> int32_t {
        if (result) {
            SetResult(result, ENGINE_HOST_STATUS_NO_NEW_FRAME,
                      ENGINE_HOST_STAGE_EDIT, 0, nullptr, m_State.load());
        }
        return 0; // pending: caller retains its last presented frame
    };
    auto dropSlot = [](AsyncReadbackSlot& slot) {
        slot.ready = false;
        slot.frameId = 0;
        slot.width = 0;
        slot.height = 0;
        slot.pboBytes = 0;
    };
    if (!m_GraphicsFactory) return reject("runtime GL context is not available");
    if (MakeRuntimeContextCurrent() != 0)
        return reject("failed to make the runtime GL context current for async readback");

    auto& gl = m_GraphicsFactory->GetGLContext();
    bool fenceFailed = false;
    PromoteAsyncReadbackSlots(pool, fenceFailed);
    if (fenceFailed) {
        ResetAsyncReadbackPool(pool, false);
        m_GraphicsFactory->UncurrentPersistentContext();
        return reject("async readback fence failed");
    }

    // Lazy producer: when the render side queued nothing yet (first poll after
    // a pump, or a consumer that stopped pumping) start one copy here so the
    // very frame that advanced the counter is never lost.
    const uint64_t fetched = lastFetchedFrameId.load();
    if (lazyTarget && currentFrameId != 0 && currentFrameId > fetched &&
        pool.lastStartedFrameId < currentFrameId && !PoolHasWork(pool)) {
        if (BeginAsyncReadback(pool, *lazyTarget, currentFrameId) != 0) {
            m_GraphicsFactory->UncurrentPersistentContext();
            return reject("failed to start async readback");
        }
        bool startedFenceFailed = false;
        PromoteAsyncReadbackSlots(pool, startedFenceFailed);
        if (startedFenceFailed) {
            ResetAsyncReadbackPool(pool, false);
            m_GraphicsFactory->UncurrentPersistentContext();
            return reject("async readback fence failed");
        }
    }

    // Serve the oldest completed copy that is still newer than what the
    // consumer already has. Anything older is a stale duplicate and is dropped.
    AsyncReadbackSlot* chosen = nullptr;
    for (uint32_t i = 0; i < AsyncReadbackPool::kSlotCount; ++i) {
        auto& slot = pool.slots[i];
        if (!slot.ready) continue;
        if (slot.frameId == 0 || slot.frameId <= fetched) {
            dropSlot(slot);
            continue;
        }
        if (!chosen || slot.startSequence < chosen->startSequence) chosen = &slot;
    }
    if (!chosen) {
        m_GraphicsFactory->UncurrentPersistentContext();
        return pending();
    }

    const int32_t readWidth = chosen->width;
    const int32_t readHeight = chosen->height;
    const uint64_t readFrame = chosen->frameId;
    const int32_t required =
        ENGINE_HOST_FRAME_PACKET_HEADER_BYTES + readWidth * readHeight * 4;
    if (readWidth <= 0 || readHeight <= 0 || capacity < required ||
        chosen->pboBytes != static_cast<int64_t>(readWidth) * readHeight * 4) {
        dropSlot(*chosen);
        m_GraphicsFactory->UncurrentPersistentContext();
        return reject("output buffer is smaller than the completed async frame");
    }

    gl.BindBuffer(GL_PIXEL_PACK_BUFFER, chosen->pbo);
    void* pixels = gl.MapBuffer(GL_PIXEL_PACK_BUFFER, GL_READ_ONLY);
    if (!pixels) {
        gl.BindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        dropSlot(*chosen);
        m_GraphicsFactory->UncurrentPersistentContext();
        return reject("async readback map failed");
    }
    const uint8_t* sourcePixels = static_cast<const uint8_t*>(pixels);
    uint8_t* destinationPixels =
        outBuffer + ENGINE_HOST_FRAME_PACKET_HEADER_BYTES;
    CopyReadbackRows(sourcePixels, destinationPixels, readWidth, readHeight,
                     topLeft);
    gl.UnmapBuffer(GL_PIXEL_PACK_BUFFER);
    gl.BindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    dropSlot(*chosen);
    m_GraphicsFactory->UncurrentPersistentContext();

    std::memcpy(outBuffer + 0, &readWidth, sizeof(int32_t));
    std::memcpy(outBuffer + 4, &readHeight, sizeof(int32_t));
    std::memcpy(outBuffer + 8, &readFrame, sizeof(uint64_t));
    lastFetchedFrameId.store(readFrame);
    if (result) {
        SetResult(result, ENGINE_HOST_STATUS_SUCCESS, ENGINE_HOST_STAGE_EDIT,
                  0, nullptr, m_State.load());
        result->frame_id = readFrame;
    }
    return required;
}

int32_t EngineHost::FetchGameViewFrame(uint8_t* outBuffer, int32_t capacity,
                                       RuntimeResult* result) {
    auto reject = [&](const char* diagnostic) -> int32_t {
        if (result) {
            FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                               ENGINE_HOST_STAGE_EDIT, diagnostic);
        }
        return -1;
    };
    if (!m_GameViewEnabled.load()) {
        if (result) {
            SetResult(result, ENGINE_HOST_STATUS_NO_NEW_FRAME,
                      ENGINE_HOST_STAGE_EDIT, 0, nullptr, m_State.load());
        }
        return 0;
    }
    if (!m_GameViewFbo || !m_GameViewFbo->IsValid() ||
        !m_GraphicsFactory || !m_RenderContext)
        return reject("game view surface is not available");
    const int32_t width = static_cast<int32_t>(m_GameViewFbo->GetWidth());
    const int32_t height = static_cast<int32_t>(m_GameViewFbo->GetHeight());
    if (width <= 0 || height <= 0 ||
        width > ENGINE_HOST_PRESENTATION_MAX_WIDTH ||
        height > ENGINE_HOST_PRESENTATION_MAX_HEIGHT)
        return reject("game view size is outside the supported range");
    const int32_t required =
        ENGINE_HOST_FRAME_PACKET_HEADER_BYTES + width * height * 4;
    if (capacity < required)
        return reject("output buffer is smaller than the game view frame requires");
    const uint64_t frameId = m_GameViewFrameId.load();
    if (frameId == 0 || frameId == m_GameViewLastFetchedFrameId.load()) {
        if (result) {
            SetResult(result, ENGINE_HOST_STATUS_NO_NEW_FRAME,
                      ENGINE_HOST_STAGE_EDIT, 0, nullptr, m_State.load());
        }
        return 0;
    }
    if (MakeRuntimeContextCurrent() != 0)
        return reject("failed to make the runtime GL context current for game view");
    auto& gl = m_GraphicsFactory->GetGLContext();
    m_GameViewFbo->Bind();
    gl.ReadBuffer(GL_COLOR_ATTACHMENT0);
    gl.ReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE,
                  outBuffer + ENGINE_HOST_FRAME_PACKET_HEADER_BYTES);
    const GLenum glError = gl.GetError();
    m_GameViewFbo->Unbind();
    m_GraphicsFactory->UncurrentPersistentContext();
    if (glError != GL_NO_ERROR)
        return reject("game view readback produced a GL error");
    std::memcpy(outBuffer + 0, &width, sizeof(int32_t));
    std::memcpy(outBuffer + 4, &height, sizeof(int32_t));
    std::memcpy(outBuffer + 8, &frameId, sizeof(uint64_t));
    m_GameViewLastFetchedFrameId.store(frameId);
    if (result) {
        SetResult(result, ENGINE_HOST_STATUS_SUCCESS, ENGINE_HOST_STAGE_EDIT,
                  0, nullptr, m_State.load());
        result->frame_id = frameId;
    }
    return required;
}

bool EngineHost::ResolveRuntimeGameCamera(Engine::Scene* scene,
                                          uint32_t width, uint32_t height,
                                          uint64_t sceneGeneration) {
    if (!scene) return false;
    for (Engine::GameObject* object : scene->GetAllEntities()) {
        if (!object || !object->IsActiveInHierarchy()) continue;
        auto* cameraComponent = object->GetComponent<Engine::CameraComponent>();
        if (!cameraComponent || !cameraComponent->IsEnabled()) continue;

        const auto& transform = object->GetTransform();
        const Engine::Vec3 position = transform.GetPosition();
        const Engine::Vec3 forward = transform.GetForward();
        if (!std::isfinite(forward.x) || !std::isfinite(forward.y) ||
            !std::isfinite(forward.z)) continue;
        const float horizontal = std::sqrt(forward.x * forward.x +
                                           forward.z * forward.z);
        if (horizontal < 1e-5f) continue;

        auto camera = std::make_unique<Engine::EditorCamera>();
        camera->SetExternalInputMode(true);
        camera->SetActive(true);
        camera->SetViewportSize(static_cast<float32>(width),
                                static_cast<float32>(height));
        camera->SetPosition(position);
        camera->SetYaw(std::atan2(forward.x, forward.z) *
                       180.0f / 3.14159265358979323846f);
        camera->SetPitch(std::atan2(forward.y, horizontal) *
                         180.0f / 3.14159265358979323846f);
        camera->SetDistance(0.0f);
        camera->SetFieldOfView(60.0f);
        camera->SetClipPlanes(0.1f, 1000.0f);
        if (cameraComponent->GetZoom() > 0.0f)
            camera->SetOrthographicSize(cameraComponent->GetZoom());
        camera->OnUpdate(0.0f);

        m_GameCamera.camera = std::move(camera);
        m_GameCamera.sceneEntityId = object->GetSceneEntityId();
        m_GameCamera.sceneGeneration = sceneGeneration;
        m_GameCamera.hasRuntimeCamera = true;
        m_GameCamera.isFallback = false;
        return true;
    }

    m_GameCamera.camera.reset();
    m_GameCamera.sceneEntityId = 0;
    m_GameCamera.sceneGeneration = sceneGeneration;
    m_GameCamera.hasRuntimeCamera = false;
    m_GameCamera.isFallback = true;
    return false;
}

int32_t EngineHost::FetchRuntimeGameCamera(uint8_t* outBuffer, int32_t capacity,
                                           RuntimeResult* result) {
    if (capacity < static_cast<int32_t>(sizeof(RuntimeGameCameraStateV1))) {
        if (result) FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
            ENGINE_HOST_STAGE_EDIT, "output buffer is smaller than the runtime camera state");
        return -1;
    }
    RuntimeGameCameraStateV1 state{};
    state.struct_size = sizeof(RuntimeGameCameraStateV1);
    state.version = 1;
    state.has_runtime_camera = m_GameCamera.hasRuntimeCamera ? 1u : 0u;
    state.is_fallback = m_GameCamera.isFallback ? 1u : 0u;
    state.active_camera_id = m_GameCamera.sceneEntityId;
    state.scene_generation = m_GameCamera.sceneGeneration;
    std::memcpy(outBuffer, &state, sizeof(state));
    if (result) {
        SetResult(result, ENGINE_HOST_STATUS_SUCCESS, ENGINE_HOST_STAGE_EDIT,
                  0, nullptr, m_State.load());
    }
    return static_cast<int32_t>(sizeof(state));
}

int32_t EngineHost::FetchTransportState(uint8_t* outBuffer, int32_t capacity,
                                        RuntimeResult* result) {
    if (capacity < static_cast<int32_t>(sizeof(TransportStateV1))) {
        if (result) FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
            ENGINE_HOST_STAGE_EDIT, "output buffer is smaller than the transport state");
        return -1;
    }
    TransportStateV1 state{};
    state.struct_size = sizeof(TransportStateV1);
    state.version = 1;
    const bool playing = m_Session && m_Session->IsPlaying();
    // The native host has no Pause primitive yet; pause is managed frame gating.
    state.state = playing ? 1u : 0u;
    state.play_count = m_PlayCount.load();
    state.stop_count = m_StopCount.load();
    state.pause_count = m_PauseCount.load();
    state.step_count = m_StepCount.load();
    state.generation = m_TransportGeneration.load();
    std::memcpy(outBuffer, &state, sizeof(state));
    if (result) {
        SetResult(result, ENGINE_HOST_STATUS_SUCCESS, ENGINE_HOST_STAGE_EDIT,
                  0, nullptr, m_State.load());
    }
    return static_cast<int32_t>(sizeof(state));
}

bool EngineHost::RenderGameViewSurface() {
    bool enabled = false;
    uint32_t width = 0, height = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        enabled = m_GameViewEnabled.load();
        width = m_GameViewWidth;
        height = m_GameViewHeight;
    }
    if (!enabled) {
        // Disabling the second surface releases its GPU memory; the next enable
        // recreates it at the requested size.
        if (m_GameViewFbo) TeardownGameViewSurface();
        else m_GameViewFrameId.store(0);
        return true;
    }
    if (!m_Application || !m_Session || !m_RenderContext ||
        !m_GraphicsFactory || !m_PresentationFbo)
        return false;
    if (width == 0 || height == 0 ||
        width > ENGINE_HOST_PRESENTATION_MAX_WIDTH ||
        height > ENGINE_HOST_PRESENTATION_MAX_HEIGHT)
        return false;
    Engine::Scene* scene = PresentationScene();
    if (!scene) return false;
    if (!m_GameViewFbo) {
        m_GameViewFbo = std::make_unique<Engine::OpenGLFramebuffer>(
            m_GraphicsFactory->GetGLContext());
        if (!m_GameViewFbo->Resize(width, height) || !m_GameViewFbo->IsValid()) {
            m_GameViewFbo.reset();
            return false;
        }
    } else if (m_GameViewFbo->GetWidth() != width ||
               m_GameViewFbo->GetHeight() != height) {
        if (!m_GameViewFbo->Resize(width, height) || !m_GameViewFbo->IsValid()) {
            m_GameViewFbo.reset();
            return false;
        }
    }

    // v1.29: Game View uses its own runtime camera resolved from an enabled
    // scene Camera component; the editor production camera is never advanced.
    ResolveRuntimeGameCamera(scene, width, height,
                             m_ViewportRuntime.SceneGeneration());
    Engine::EditorCamera* gameCamera =
        m_GameCamera.hasRuntimeCamera && m_GameCamera.camera
            ? m_GameCamera.camera.get()
            : nullptr;

    m_Application->SetProductionPickPassEnabled(false);
    m_Application->SetProduction3DPickEnabled(false);
    // Clear() internally unbinds, so clear before binding (same invariant as the
    // main presentation target).
    m_GameViewFbo->Clear(0.03f, 0.04f, 0.06f, 1.0f);
    m_GameViewFbo->Bind();
    m_GraphicsFactory->GetGLContext().Viewport(0, 0, width, height);
    m_Application->SetProductionRenderTargetFbo(
        m_GameViewFbo->GetFramebufferID());
    m_Application->SetProductionRenderTargetDepthTexture(
        m_GameViewFbo->GetDepthTextureID());
    const bool rendered2D = m_Application->RenderProductionFrame(
        *m_RenderContext, *scene, width, height);
    const bool rendered3D = m_Application->RenderProduction3DFrame(
        *m_RenderContext, *scene, width, height, /*deltaSeconds=*/0.0f,
        /*drawEditorOverlays=*/false, /*cameraOverride=*/gameCamera,
        /*advanceParticles=*/false);
    m_GameViewFbo->Unbind();
    m_Application->SetProductionRenderTargetFbo(
        m_PresentationFbo->GetFramebufferID());
    m_Application->SetProductionRenderTargetDepthTexture(
        m_PresentationFbo->GetDepthTextureID());
    // A runtime camera owns its own viewport; the editor camera was not touched
    // by this render. Keep its aspect synchronized for the next presentation.
    if (auto* camera = m_Application->GetProduction3DCameraMutable()) {
        camera->SetViewportSize(
            static_cast<float>(m_PresentationFbo->GetWidth()),
            static_cast<float>(m_PresentationFbo->GetHeight()));
        camera->OnUpdate(0.0f);
    }
    m_GameViewFrameId.store(m_FrameId.load() + 1);
    return rendered2D || rendered3D;
}

void EngineHost::TeardownGameViewSurface() noexcept {
    m_GameViewFrameId.store(0);
    m_GameViewLastFetchedFrameId.store(0);
    m_GameViewAsyncUsed = false;
    CancelAsyncGameViewReadback(true);
    if (m_GameViewFbo) {
        try { m_GameViewFbo.reset(); } catch (...) {}
    }
}

int32_t EngineHost::FetchAsyncPresentationFrame(uint8_t* outBuffer,
                                               int32_t capacity,
                                               RuntimeResult* result,
                                               bool topLeft) {
    if (!m_PresentationFbo || !m_GraphicsFactory || !m_RenderContext) {
        if (result) {
            FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                               ENGINE_HOST_STAGE_EDIT,
                               "presentation target is not available; open a project first");
        }
        return -1;
    }
    if (!m_PresentationTargetValid.load() || !m_PresentationFbo->IsValid()) {
        if (result) {
            SetResult(result, ENGINE_HOST_STATUS_NO_NEW_FRAME,
                      ENGINE_HOST_STAGE_EDIT, 0, nullptr, m_State.load());
        }
        return 0;
    }
    const int32_t width = static_cast<int32_t>(m_PresentationFbo->GetWidth());
    const int32_t height = static_cast<int32_t>(m_PresentationFbo->GetHeight());
    if (width <= 0 || height <= 0 ||
        width > ENGINE_HOST_PRESENTATION_MAX_WIDTH ||
        height > ENGINE_HOST_PRESENTATION_MAX_HEIGHT) {
        if (result) {
            FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                               ENGINE_HOST_STAGE_EDIT,
                               "presentation target size is outside the supported range");
        }
        return -1;
    }
    if (capacity < ENGINE_HOST_FRAME_PACKET_HEADER_BYTES + width * height * 4) {
        if (result) {
            FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                               ENGINE_HOST_STAGE_EDIT,
                               "output buffer is smaller than the frame packet requires");
        }
        return -1;
    }
    // From this point on the caller is on the async path, so the render side
    // keeps a DMA copy queued for every frame it produces.
    m_AsyncPresentationUsed = true;
    return FetchAsyncPooledFrame(m_AsyncReadback, m_LastFetchedFrameId,
                                 m_PresentationFbo.get(), m_FrameId.load(),
                                 outBuffer, capacity, result, topLeft);
}

int32_t EngineHost::FetchAsyncGameViewFrame(uint8_t* outBuffer,
                                            int32_t capacity,
                                            RuntimeResult* result,
                                            bool topLeft) {
    if (!m_GameViewEnabled.load()) {
        if (result) {
            SetResult(result, ENGINE_HOST_STATUS_NO_NEW_FRAME,
                      ENGINE_HOST_STAGE_EDIT, 0, nullptr, m_State.load());
        }
        return 0;
    }
    if (!m_GameViewFbo || !m_GameViewFbo->IsValid() ||
        !m_GraphicsFactory || !m_RenderContext) {
        if (result) {
            FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                               ENGINE_HOST_STAGE_EDIT,
                               "game view surface is not available");
        }
        return -1;
    }
    const int32_t width = static_cast<int32_t>(m_GameViewFbo->GetWidth());
    const int32_t height = static_cast<int32_t>(m_GameViewFbo->GetHeight());
    if (width <= 0 || height <= 0 ||
        width > ENGINE_HOST_PRESENTATION_MAX_WIDTH ||
        height > ENGINE_HOST_PRESENTATION_MAX_HEIGHT) {
        if (result) {
            FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                               ENGINE_HOST_STAGE_EDIT,
                               "game view size is outside the supported range");
        }
        return -1;
    }
    if (capacity < ENGINE_HOST_FRAME_PACKET_HEADER_BYTES + width * height * 4) {
        if (result) {
            FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                               ENGINE_HOST_STAGE_EDIT,
                               "output buffer is smaller than the game view frame requires");
        }
        return -1;
    }
    m_GameViewAsyncUsed = true;
    return FetchAsyncPooledFrame(m_GameViewAsyncReadback,
                                 m_GameViewLastFetchedFrameId,
                                 m_GameViewFbo.get(), m_GameViewFrameId.load(),
                                 outBuffer, capacity, result, topLeft);
}

// VP4-C4: depth-region readback for managed gizmo occlusion. This is an
// additive mode of the existing GET_PRESENTATION_FRAME fetch op (arg0 = 1),
// not a new op or export, so the v1.23 / 76-op ABI surface is unchanged.
// `region` is "x,y,w,h" in canonical top-left framebuffer pixels.
int32_t EngineHost::FetchViewportDepthRegion(const char* region,
                                             uint8_t* outBuffer,
                                             int32_t capacity,
                                             RuntimeResult* result) {
    auto reject = [&](const char* diagnostic) -> int32_t {
        if (result) {
            FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                               ENGINE_HOST_STAGE_EDIT, diagnostic);
        }
        return -1;
    };
    if (!region || !outBuffer) return reject("depth region is missing");
    if (!m_PresentationFbo || !m_GraphicsFactory || !m_RenderContext)
        return reject("presentation target is not available");
    if (!m_PresentationTargetValid.load() || !m_PresentationFbo->IsValid())
        return reject("presentation target is not valid");
    int x = 0, y = 0, w = 0, h = 0;
    if (std::sscanf(region, "%d,%d,%d,%d", &x, &y, &w, &h) != 4)
        return reject("depth region must be x,y,w,h");
    const int width = static_cast<int>(m_PresentationFbo->GetWidth());
    const int height = static_cast<int>(m_PresentationFbo->GetHeight());
    if (width <= 0 || height <= 0) return reject("presentation size is invalid");
    if (w <= 0 || h <= 0 || x < 0 || y < 0 ||
        x > width - w || y > height - h)
        return reject("depth region is outside the presentation target");
    constexpr int kMaxDepthRegionPixels = 512 * 512;
    if (w > kMaxDepthRegionPixels / h)
        return reject("depth region exceeds the 512x512 cap");
    const int32_t required = static_cast<int32_t>(w) * h *
                             static_cast<int32_t>(sizeof(float));
    if (capacity < required)
        return reject("output buffer is smaller than the depth region requires");
    if (MakeRuntimeContextCurrent() != 0)
        return reject("failed to make the runtime GL context current");
    auto& gl = m_GraphicsFactory->GetGLContext();
    m_PresentationFbo->Bind();
    gl.ReadPixels(x, height - (y + h), w, h,
                  GL_DEPTH_COMPONENT, GL_FLOAT, outBuffer);
    const GLenum glError = gl.GetError();
    m_PresentationFbo->Unbind();
    m_GraphicsFactory->UncurrentPersistentContext();
    if (glError != GL_NO_ERROR)
        return reject("depth-region readback produced a GL error");
    return required;
}

int32_t EngineHost::Fetch(int32_t op,
                          int32_t arg0,
                          const char* strArg,
                          const char* strArg2,
                          const char* strArg3,
                          uint8_t* outBuffer,
                          int32_t capacity,
                          RuntimeResult* result) {
    if (!result) return -1;
    if (!IsKnownOp(op) || MinFetchCapacityForOp(op) == 0) {
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_INVALID_STATE,
                           ENGINE_HOST_STAGE_EDIT,
                           "unknown or non-fetch editor op");
        return -1;
    }
    const int32_t minCapacity = MinFetchCapacityForOp(op);
    if (capacity < minCapacity) {
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_INVALID_STATE,
                           ENGINE_HOST_STAGE_EDIT,
                           "output buffer is smaller than the op requires");
        return -1;
    }
    return Submit([this, op, arg0, strArg, strArg2, strArg3,
                   outBuffer, capacity, result]() {
        // v1.27 observation ops are meaningful before a project is attached:
        // projection state is all-zero and metadata describes the idle host.
        if (op != ENGINE_HOST_OP_GET_RENDER_FRAME_METADATA &&
            op != ENGINE_HOST_OP_GET_SCENE_PROJECTION_STATE &&
            op != ENGINE_HOST_OP_GET_PRESENTATION_SURFACE_STATE &&
            op != ENGINE_HOST_OP_GET_PRESENTATION_SHARED_TEXTURE &&
            !RequireSessionForEdit(result)) return -1;
          const int32_t code = ExecuteFetchOp(op,
                                              arg0,
                                              strArg,
                                              strArg2,
                                              strArg3,
                                              outBuffer,
                                              capacity,
                                              result);
          // HRC-3 P2：`NO_NEW_FRAME` 是**成功语义的"没有新帧"**，不是失败，
          // 也不是"成功交出一帧"。绝不能被下面的 SUCCESS 覆盖掉。
          if (result && code >= 0 &&
              result->status != ENGINE_HOST_STATUS_NO_NEW_FRAME) {
              SetResult(result,
                        ENGINE_HOST_STATUS_SUCCESS,
                        ENGINE_HOST_STAGE_EDIT,
                        0,
                        nullptr,
                        m_State.load());
          }
          return code;
    }, result, ENGINE_HOST_STAGE_EDIT);
}

int32_t EngineHost::EnqueuePendingEdit(int32_t op,
                                       int32_t arg0,
                                       int32_t arg1,
                                       RuntimeResult* result) {
    return EnqueuePendingEdit(op, arg0, arg1, 0.0f, 0.0f, result);
}

int32_t EngineHost::EnqueuePendingEdit(int32_t op,
                                       int32_t arg0,
                                       int32_t arg1,
                                       float fx,
                                       float fy,
                                       RuntimeResult* result) {
    return EnqueuePendingEdit(op, arg0, arg1, fx, fy, false, 0.0f, 0.0f,
                              0.0f, 0.0f, result);
}

int32_t EngineHost::EnqueuePendingEdit(int32_t op,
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
                                       int32_t maskKind,
                                       float circleX,
                                       float circleY,
                                       float circleRadius,
                                       std::vector<float> polygon) {
    PendingEdit edit;
    // D3-H8���ܾ����������ڼ�¼��mutation �ڽ�������У�ͬ FetchPickResult����
    // ������**����**��Ǳ��ȱ�ݣ�host ����������ʱ�ľܾ�·�������� D3 �أ�
    // ������ͬһ������ȨΥ�棬����һ���޵���
    bool notAccepting = false;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_AcceptingCommands.load() || m_StopRequested.load()) {
            notAccepting = true;
        } else {
            edit.id = m_NextEditId++;
            edit.op = op;
            edit.arg0 = arg0;
            edit.arg1 = arg1;
            edit.fx = fx;
            edit.fy = fy;
            edit.regionPick = regionPick;
            edit.rx0 = rx0;
            edit.ry0 = ry0;
            edit.rx1 = rx1;
            edit.ry1 = ry1;
            edit.maskKind = maskKind;
            edit.circleX = circleX;
            edit.circleY = circleY;
            edit.circleRadius = circleRadius;
            edit.polygon = std::move(polygon);
            m_PendingEdits.push_back(edit);
            // D3-H8-1：PICK 一旦**受理**就占据 capacity=1，
            // 此刻 request 仍在 pending 队列里、尚未 dispatch。
            if (op == ENGINE_HOST_OP_PICK) {
                m_PickOutstandingRequestId = static_cast<uint64_t>(edit.id);
                m_PickOutstandingGeneration = m_Generation.load();
            }
        }
    }
    if (notAccepting) {
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_INVALID_STATE,
                           ENGINE_HOST_STAGE_EDIT,
                           "host is not accepting commands");
        return -1;
    }
    ++m_PendingEditAccepted;
    // accepted != executed：执行结果只能由下一次 PumpOneFrame 产生。
    SetResult(result,
              ENGINE_HOST_STATUS_EDIT_ACCEPTED,
              ENGINE_HOST_STAGE_EDIT,
              0,
              "edit accepted; execution is deferred to the next frame",
              m_State.load());
    result->operation_id = static_cast<uint64_t>(edit.id);
    return static_cast<int32_t>(edit.id);
}

int32_t EngineHost::EnqueueProjectionEdit(const std::string& projectionJson,
                                          RuntimeResult* result) {
    if (projectionJson.empty() || projectionJson.size() > 4u * 1024u * 1024u) {
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_INVALID_STATE,
                           ENGINE_HOST_STAGE_EDIT,
                           "scene projection payload is empty or too large");
        return -1;
    }
    PendingEdit edit;
    bool notAccepting = false;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_AcceptingCommands.load() || m_StopRequested.load()) {
            notAccepting = true;
        } else {
            edit.id = m_NextEditId++;
            edit.op = ENGINE_HOST_OP_APPLY_SCENE_PROJECTION;
            edit.text = projectionJson;
            m_PendingEdits.push_back(edit);
        }
    }
    if (notAccepting) {
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_INVALID_STATE,
                           ENGINE_HOST_STAGE_EDIT,
                           "host is not accepting commands");
        return -1;
    }
    ++m_PendingEditAccepted;
    SetResult(result,
              ENGINE_HOST_STATUS_EDIT_ACCEPTED,
              ENGINE_HOST_STAGE_EDIT,
              0,
              "scene projection accepted; execution is deferred to the next frame",
              m_State.load());
    result->operation_id = static_cast<uint64_t>(edit.id);
    return static_cast<int32_t>(edit.id);
}

bool EngineHost::HasOutstandingPickResult() const noexcept {
    std::lock_guard<std::mutex> lock(m_Mutex);
    // outstanding = 已登记的本帧请求，或已产出但尚未被 Fetch 取走的结果。
    return m_PickFrameRequest.active ||
           (m_PickResultPresent && !m_PickResultFetched) ||
           (m_RegionPickResult.present && !m_RegionPickResult.fetched);
}

void EngineHost::InvalidatePickResult(const char* diagnostic) noexcept {
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (m_PickFrameRequest.requestSequence != 0) {
        m_ViewportRuntime.Complete(m_PickFrameRequest.requestSequence,
            m_PickFrameRequest.viewportId,
            m_PickFrameRequest.surfaceGeneration,
            m_PickFrameRequest.sceneGeneration,
            ViewportCompletionStatus::Cancelled);
    }
    m_PickFrameRequest = PickFrameRequest{};
    // D3-H8-2 / H8-3：teardown 必须作废**全部** pick 状态 ——
    // 包括「已受理但仍在 pending 队列、尚未 dispatch」的那一个。
    // 此前只看 m_PickResultPresent，因此 Stop() 之后 Fetch 仍能成功返回旧结果。
    if (m_PickOutstandingRequestId != 0 ||
        (m_PickResultPresent && !m_PickResultFetched)) {
        m_PickResultInvalidated = true;
    }
    if (m_RegionPickResult.present && !m_RegionPickResult.fetched) {
        m_RegionPickInvalidated = true;
    }
    m_RegionPickResult.present = false;
    m_RegionPickResult.fetched = false;
    m_RegionPickResult.entities.clear();
    m_PickOutstandingRequestId = 0;
    m_PickOutstandingGeneration = 0;
    m_HoverState.inside = false;
    m_HoverState.hoverEntityId = 0;
                m_HoverState.hoverObjectId = 0;
    // 刻意**不**清 m_PickResultPresent：Fetch 需要据此区分
    // "被 teardown 作废"（INVALID_STATE + STAGE_SHUTDOWN）与"本来就没有"。
    (void)diagnostic;
}

bool EngineHost::RejectPickIfBusy(RuntimeResult* result) {
    bool busy = false;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        // Reclaim a result from a previous teardown/generation; it can never
        // become fetchable, so it must not pin the capacity forever.
        if (m_PickResultInvalidated || m_RegionPickInvalidated ||
            (m_PickOutstandingRequestId != 0 &&
             m_PickOutstandingGeneration != m_Generation.load())) {
            m_PickOutstandingRequestId = 0;
            m_PickOutstandingGeneration = 0;
            m_PickResultPresent = false;
            m_PickResultFetched = false;
            m_RegionPickResult = RegionPickResultState{};
        }
        busy = m_PickOutstandingRequestId != 0 ||
               m_PickFrameRequest.active ||
               (m_PickResultPresent && !m_PickResultFetched) ||
               (m_RegionPickResult.present && !m_RegionPickResult.fetched);
        if (!busy) {
            m_PickResultInvalidated = false;
            m_RegionPickInvalidated = false;
            m_PickResultPresent = false;
            m_PickResultFetched = false;
            m_RegionPickResult = RegionPickResultState{};
        }
    }
    if (busy) {
        FillRejectedResult(result,
                           ENGINE_HOST_STATUS_PICK_BUSY,
                           ENGINE_HOST_STAGE_EDIT,
                           "a pick result is still outstanding; fetch it first");
        return true;
    }
    return false;
}

int32_t EngineHost::EnqueuePickRequest(float x, float y, RuntimeResult* result) {
    if (!m_ViewportRuntime.CanAcceptRequests()) {
        FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                           ENGINE_HOST_STAGE_EDIT,
                           "viewport is closing or destroyed");
        return -1;
    }
    if (RejectPickIfBusy(result)) return -1;
    return EnqueuePendingEdit(ENGINE_HOST_OP_PICK, 0, 0, x, y, result);
}

int32_t EngineHost::EnqueueRegionPickRequest(const float* rect,
                                              int32_t maskKind,
                                              const char* polygonText,
                                              RuntimeResult* result) {
    if (!rect || !std::isfinite(rect[0]) || !std::isfinite(rect[1]) ||
        !std::isfinite(rect[2]) || !std::isfinite(rect[3])) {
        FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                           ENGINE_HOST_STAGE_EDIT,
                           "region pick requires four finite rectangle values");
        return -1;
    }
    if (maskKind != 0 && maskKind != ENGINE_HOST_PICK_ARG_REGION &&
        maskKind != ENGINE_HOST_PICK_ARG_CIRCLE &&
        maskKind != ENGINE_HOST_PICK_ARG_POLYGON) {
        FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                           ENGINE_HOST_STAGE_EDIT,
                           "region pick mask kind is not supported");
        return -1;
    }
    if (!m_ViewportRuntime.CanAcceptRequests()) {
        FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                           ENGINE_HOST_STAGE_EDIT,
                           "viewport is closing or destroyed");
        return -1;
    }
    if (RejectPickIfBusy(result)) return -1;

    float x0 = rect[0] < rect[2] ? rect[0] : rect[2];
    float y0 = rect[1] < rect[3] ? rect[1] : rect[3];
    float x1 = rect[0] < rect[2] ? rect[2] : rect[0];
    float y1 = rect[1] < rect[3] ? rect[3] : rect[1];
    float circleX = 0.0f;
    float circleY = 0.0f;
    float circleRadius = 0.0f;
    std::vector<float> polygon;

    if (maskKind == ENGINE_HOST_PICK_ARG_CIRCLE) {
        circleX = rect[0];
        circleY = rect[1];
        circleRadius = rect[2];
        if (!std::isfinite(circleRadius) || circleRadius < 0.0f) {
            FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                               ENGINE_HOST_STAGE_EDIT,
                               "circle pick requires a finite non-negative radius");
            return -1;
        }
        x0 = circleX - circleRadius;
        y0 = circleY - circleRadius;
        x1 = circleX + circleRadius;
        y1 = circleY + circleRadius;
    } else if (maskKind == ENGINE_HOST_PICK_ARG_POLYGON) {
        std::string parseError;
        if (!ViewportSelectionMask::ParsePolygon(polygonText, polygon,
                                                 &parseError)) {
            FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                               ENGINE_HOST_STAGE_EDIT, parseError.c_str());
            return -1;
        }
        // Derive the readback bounds from the outline itself so a stale or
        // inconsistent caller rectangle can never shrink the candidate set.
        x0 = x1 = polygon[0];
        y0 = y1 = polygon[1];
        for (size_t i = 0; i + 1 < polygon.size(); i += 2) {
            x0 = std::min(x0, polygon[i]);
            x1 = std::max(x1, polygon[i]);
            y0 = std::min(y0, polygon[i + 1]);
            y1 = std::max(y1, polygon[i + 1]);
        }
    }

    const int32_t opArg = maskKind == ENGINE_HOST_PICK_ARG_CIRCLE
        ? ENGINE_HOST_PICK_ARG_CIRCLE
        : maskKind == ENGINE_HOST_PICK_ARG_POLYGON
            ? ENGINE_HOST_PICK_ARG_POLYGON
            : ENGINE_HOST_PICK_ARG_REGION;

    return EnqueuePendingEdit(ENGINE_HOST_OP_PICK, opArg, 0, x0, y0, true,
                              x0, y0, x1, y1, result, opArg,
                              circleX, circleY, circleRadius,
                              std::move(polygon));
}
/// v1.4 / P-1：命中实体 ID → **当前场景快照**中的索引。
///
/// 语义要点（三条都刻意不做"尽力而为"）：
///   1. 存在性判定走 `Scene::FindByID`（canonical 身份 API），**不**假设 ID 与下标有算术关系；
///      找到之后再定位下标，因此删除/重排都不会把结果错位到邻居实体上。
///   2. 场景未附着、场景为空、ID 不在场景中 —— 一律返回 `ENGINE_HOST_PICK_INDEX_NONE`。
///   3. 索引是**该次调用时**的快照位置；跨帧稳定性由 `frame_id` 承担（调用方负责
///      stale 判定），本函数不缓存、不承诺跨帧一致。
uint32_t EngineHost::ResolveSceneIndexForEntityId(uint32_t entityId) noexcept {
    if (entityId == 0 || !m_Session) return ENGINE_HOST_PICK_INDEX_NONE;
    Engine::Scene* scene = PresentationScene();
    if (!scene) return ENGINE_HOST_PICK_INDEX_NONE;
    // 1) 身份判定：实体是否仍存在于场景中。
    if (scene->FindByID(entityId) == nullptr) return ENGINE_HOST_PICK_INDEX_NONE;
    // 2) 定位下标：与 `EditorSession` 的 entityIndex 使用同一个容器与同一顺序。
    const auto objects = scene->GetAllEntities();
    for (size_t i = 0; i < objects.size(); ++i) {
        if (objects[i] && objects[i]->GetID() == entityId) {
            return static_cast<uint32_t>(i);
        }
    }
    // FindByID 命中但遍历未命中：只可能来自并发修改（场景在两次读取之间变化）。
    // fail-closed，绝不退化成"就用 0"。
    return ENGINE_HOST_PICK_INDEX_NONE;
}

uint64_t EngineHost::ResolveSceneEntityIdForObjectId(uint32_t objectId) const noexcept {
    if (objectId == 0 || !m_Session) return 0;
    Engine::Scene* scene = PresentationScene();
    if (!scene) return 0;
    Engine::GameObject* object = scene->FindByID(objectId);
    return object ? object->GetSceneEntityId() : 0;
}

void EngineHost::UpdateSelectionHighlightTokens() {
    std::vector<uint32_t> objectIds;
    if (Engine::Scene* scene = PresentationScene(); scene && !m_SelectionSceneIds.empty()) {
        for (Engine::GameObject* object : scene->GetAllEntities()) {
            if (!object) continue;
            const uint64_t sceneEntityId = object->GetSceneEntityId();
            if (sceneEntityId == 0) continue;
            if (std::find(m_SelectionSceneIds.begin(), m_SelectionSceneIds.end(),
                          sceneEntityId) == m_SelectionSceneIds.end())
                continue;
            objectIds.push_back(static_cast<uint32_t>(object->GetID()));
        }
    }
    m_SelectionObjectIds = std::move(objectIds);
    if (m_Application)
        m_Application->SetSelectionHighlightObjectIds(m_SelectionObjectIds);
}

void EngineHost::SetProductionDebugDrawCallback(
    Engine::Application::ProductionDebugDrawCallback cb) {
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (m_Application) {
        m_Application->SetProductionDebugDrawCallback(std::move(cb));
    }
}

int32_t EngineHost::EnqueueCameraInput(const float* values, int32_t payloadVersion,
                                       int32_t gizmoFlags,
                                       const char* selectionSceneIdsText,
                                       RuntimeResult* result) {
    auto reject = [&](const char* diagnostic) -> int32_t {
        if (result) {
            FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                               ENGINE_HOST_STAGE_EDIT, diagnostic);
        }
        return -1;
    };
    if (!values) {
        return reject("set camera input requires floatArg");
    }
    Engine::EditorCameraInput input{};
    input.mouseDeltaX = values[0];
    input.mouseDeltaY = values[1];
    input.mouseWheel = values[2];
    input.rightDown = values[3] != 0.0f;
    input.middleDown = values[4] != 0.0f;
    input.leftDown = values[5] != 0.0f;
    input.altHeld = values[6] != 0.0f;
    input.shiftHeld = values[7] != 0.0f;
    input.keyW = values[8] != 0.0f;
    input.keyS = values[9] != 0.0f;
    input.keyA = values[10] != 0.0f;
    input.keyD = values[11] != 0.0f;
    input.keyE = values[12] != 0.0f;
    input.keyQ = values[13] != 0.0f;
    input.keyUp = values[14] != 0.0f;
    input.keyDown = values[15] != 0.0f;
    input.keyLeft = values[16] != 0.0f;
    input.keyRight = values[17] != 0.0f;
    input.deltaTime = values[18];
    if (input.deltaTime <= 0.0f) input.deltaTime = 0.016f;

    float hoverX = 0.0f, hoverY = 0.0f;
    bool hoverInside = false;
    std::vector<uint64_t> selectionSceneIds;
    bool hasCursorPosition = false;
    Engine::Vec3 parsedCursorPosition{};
    bool hasGizmoBasis = false;
    Engine::Vec3 parsedGizmoBasis[3]{};
    if (payloadVersion >= 1) {
        if (!std::isfinite(values[19]) || !std::isfinite(values[20]) ||
            !std::isfinite(values[21]))
            return reject("hover pointer values must be finite");
        hoverX = values[19];
        hoverY = values[20];
        hoverInside = values[21] != 0.0f;
    }
    if (payloadVersion >= 2) {
        if (!std::isfinite(values[22]))
            return reject("selection count must be finite");
        const int32_t count = static_cast<int32_t>(values[22]);
        // Exact ids use strArg; the float slots only carry the legacy 16.
        if (count < 0 || count > kMaxSelectionSceneIds ||
            (selectionSceneIdsText == nullptr && count > 16))
            return reject("selection count is out of range");
        selectionSceneIds.reserve(static_cast<size_t>(count));
        if (selectionSceneIdsText) {
            // Exact 64-bit ids travel in the existing strArg slot. The frozen
            // float payload remains compatible with older callers, but floats
            // cannot round-trip SHA-derived 64-bit scene identities. The same
            // string may carry an optional `;c=x,y,z` 3D-cursor suffix used by
            // the cursor pivot; legacy callers never include it.
            std::string_view text(selectionSceneIdsText);
            std::string_view idText = text;
            std::string_view cursorText;
            const size_t separator = text.find(';');
            if (separator != std::string_view::npos) {
                idText = text.substr(0, separator);
                cursorText = text.substr(separator + 1);
            }
            size_t cursor = 0;
            while (cursor < idText.size()) {
                const size_t comma = idText.find(',', cursor);
                const size_t end = comma == std::string_view::npos ? idText.size() : comma;
                const std::string_view token = idText.substr(cursor, end - cursor);
                uint64_t id = 0;
                const auto parsed = std::from_chars(token.data(), token.data() + token.size(), id);
                if (token.empty() || parsed.ec != std::errc{} ||
                    parsed.ptr != token.data() + token.size() || id == 0) {
                    return reject("selection entity id list is invalid");
                }
                selectionSceneIds.push_back(id);
                if (selectionSceneIds.size() > static_cast<size_t>(count))
                    return reject("selection count does not match id list");
                cursor = end == idText.size() ? end : end + 1;
            }
            if (selectionSceneIds.size() != static_cast<size_t>(count))
                return reject("selection count does not match id list");
            const auto parseFloatList = [](
                std::string_view payload, float* parsedValues, int wanted) {
                const char* position = payload.data();
                const char* limit = payload.data() + payload.size();
                for (int index = 0; index < wanted; ++index) {
                    auto parsed = std::from_chars(
                        position, limit, parsedValues[index]);
                    if (parsed.ec != std::errc{} || parsed.ptr == position ||
                        !std::isfinite(parsedValues[index])) {
                        return false;
                    }
                    position = parsed.ptr;
                    if (index < wanted - 1) {
                        if (position == limit || *position != ',')
                            return false;
                        ++position;
                    }
                }
                return position == limit;
            };

            std::string_view suffix = cursorText;
            while (!suffix.empty()) {
                const size_t next = suffix.find(';');
                const std::string_view segment =
                    next == std::string_view::npos
                        ? suffix
                        : suffix.substr(0, next);
                if (segment.size() >= 2 && segment.substr(0, 2) == "c=") {
                    float cursorValues[3]{};
                    if (!parseFloatList(
                            segment.substr(2), cursorValues, 3)) {
                        return reject("cursor payload is invalid");
                    }
                    parsedCursorPosition = Engine::Vec3{
                        cursorValues[0], cursorValues[1], cursorValues[2]};
                    hasCursorPosition = true;
                } else if (segment.size() >= 2 &&
                           segment.substr(0, 2) == "g=") {
                    float basisValues[9]{};
                    if (!parseFloatList(
                            segment.substr(2), basisValues, 9)) {
                        return reject("gizmo basis payload is invalid");
                    }
                    parsedGizmoBasis[0] = Engine::Vec3{
                        basisValues[0], basisValues[1], basisValues[2]};
                    parsedGizmoBasis[1] = Engine::Vec3{
                        basisValues[3], basisValues[4], basisValues[5]};
                    parsedGizmoBasis[2] = Engine::Vec3{
                        basisValues[6], basisValues[7], basisValues[8]};
                    for (const auto& axis : parsedGizmoBasis) {
                        if (Engine::Vec3::Length(axis) < 1e-4f)
                            return reject("gizmo basis payload is invalid");
                    }
                    hasGizmoBasis = true;
                } else {
                    return reject("gizmo payload segment is invalid");
                }
                if (next == std::string_view::npos) break;
                suffix = suffix.substr(next + 1);
            }
        } else {
            for (int32_t i = 0; i < count; ++i) {
                const float raw = values[23 + i];
                if (!std::isfinite(raw) || raw < 1.0f)
                    return reject("selection entity id is invalid");
                selectionSceneIds.push_back(static_cast<uint64_t>(raw));
            }
        }
    }
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_ProductionCameraInput = input;
        m_ProductionCameraInputPending = true;
        m_ProductionGizmoFlags = (gizmoFlags & 0x8) != 0
                                     ? gizmoFlags
                                     : (0x8 | (1 << 1));
        if (m_HoverState.lastX != hoverX || m_HoverState.lastY != hoverY ||
            m_HoverState.inside != hoverInside)
            ++m_HoverState.queryRevision;
        m_HoverState.lastX = hoverX;
        m_HoverState.lastY = hoverY;
        m_HoverState.inside = hoverInside;
        if (hasCursorPosition)
            m_ProductionCursorPosition = parsedCursorPosition;
        m_ProductionGizmoBasis[0] = parsedGizmoBasis[0];
        m_ProductionGizmoBasis[1] = parsedGizmoBasis[1];
        m_ProductionGizmoBasis[2] = parsedGizmoBasis[2];
        m_ProductionGizmoBasisValid = hasGizmoBasis;
        if (payloadVersion >= 2) m_SelectionSceneIds = std::move(selectionSceneIds);
    }
    if (result) {
        SetResult(result, ENGINE_HOST_STATUS_SUCCESS, ENGINE_HOST_STAGE_EDIT, 0,
                  nullptr, m_State.load());
    }
    return 0;
}

int32_t EngineHost::EnqueueViewportResize(const float* widthHeight,
                                          RuntimeResult* result,
                                          bool forceRecreate) {
    auto reject = [&](const char* diagnostic) -> int32_t {
        if (result) {
            FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                               ENGINE_HOST_STAGE_EDIT, diagnostic);
        }
        return -1;
    };
    if (!widthHeight) {
        return reject("set viewport size requires floatArg = [width, height]");
    }
    const float rawWidth = widthHeight[0];
    const float rawHeight = widthHeight[1];
    if (!std::isfinite(rawWidth) || !std::isfinite(rawHeight)) {
        return reject("viewport size must be finite");
    }
    if (rawWidth <= 0.0f || rawHeight <= 0.0f) {
        return reject("viewport size must be positive; zero/negative is rejected, not clamped");
    }
    if (rawWidth > static_cast<float>(ENGINE_HOST_PRESENTATION_MAX_WIDTH) ||
        rawHeight > static_cast<float>(ENGINE_HOST_PRESENTATION_MAX_HEIGHT)) {
        return reject("viewport size exceeds the maximum presentation size");
    }
    const long w = std::lround(rawWidth);
    const long h = std::lround(rawHeight);
    if (w <= 0 || h <= 0) {
        return reject("viewport size rounds to zero pixels");
    }
    {
        if (!m_ViewportRuntime.CanAcceptRequests())
            return reject("viewport is closing or destroyed");
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_PresentationFbo) {
            return reject("presentation target is not available; open a project first");
        }
        if (auto previous = m_ViewportRuntime.FindOpen(ViewportRequestKind::Resize))
            m_ViewportRuntime.Complete(previous->request_sequence,
                previous->viewport_id, previous->surface_generation,
                previous->scene_generation, ViewportCompletionStatus::Stale);
        PendingViewportSize request;
        request.active = true;
        request.width = static_cast<uint32_t>(w);
        request.height = static_cast<uint32_t>(h);
        request.forceRecreate = forceRecreate;
        request.viewportId = 1;
        request.surfaceGeneration = m_ViewportRuntime.SurfaceGeneration();
        request.sceneGeneration = m_ViewportRuntime.SceneGeneration();
        request.requestSequence = m_ViewportRuntime.BeginRequest(
            request.viewportId, ViewportRequestKind::Resize,
            request.surfaceGeneration, request.sceneGeneration);
        m_PendingViewportSize = request;
    }
    if (result) {
        SetResult(result, ENGINE_HOST_STATUS_SUCCESS, ENGINE_HOST_STAGE_EDIT, 0,
                  nullptr, m_State.load());
    }
    return 0;
}
int32_t EngineHost::RecreatePresentationSurface(RuntimeResult* result) {
    uint32_t width = 0;
    uint32_t height = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_PresentationFbo) {
            if (result) FillRejectedResult(result, ENGINE_HOST_STATUS_INVALID_STATE,
                ENGINE_HOST_STAGE_FBO, "presentation target is not available");
            return -1;
        }
        width = m_PresentationFbo->GetWidth();
        height = m_PresentationFbo->GetHeight();
    }
    float size[2] = {static_cast<float>(width), static_cast<float>(height)};
    return EnqueueViewportResize(size, result, true);
}

uint64_t EngineHost::PresentationSurfaceGeneration() const {
    return m_ViewportRuntime.SurfaceGeneration();
}

uint32_t EngineHost::RetiredPresentationSurfaceCount() const {
    return static_cast<uint32_t>(m_RetiredPresentationSurfaces.size());
}

#if ENGINE_HOST_DEBUG_CONTROL
void EngineHost::MaybeInjectDebugSurfaceRecreate() {
    if (m_DebugRecreateOnceConsumed || !DebugControlFlag(kDebugRecreateOnce) ||
        m_FrameId.load() < kDebugRecreateMinFrames) return;
    uint32_t width = 0;
    uint32_t height = 0;
    uint64_t generation = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_PresentationFbo || !m_PresentationTargetValid.load() ||
            m_PendingViewportSize.active) return;
        width = m_PresentationFbo->GetWidth();
        height = m_PresentationFbo->GetHeight();
        generation = m_ViewportRuntime.SurfaceGeneration();
    }
    if (width == 0 || height == 0) return;
    if (RecreatePresentationSurface(nullptr) != 0) return;
    m_DebugRecreateOnceConsumed = true;
    uint64_t sequence = 0;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (auto open = m_ViewportRuntime.FindOpen(ViewportRequestKind::Resize))
            sequence = open->request_sequence;
    }
    ENGINE_HOST_SURFACE_DEBUG_LOG(
        "SURFACE_RECREATE_REQUESTED request_sequence={} viewport_id=1 "
        "old_generation={} target={}x{} source=debug_once",
        sequence, generation, width, height);
}
#endif

uint32_t EngineHost::ReleasedPresentationSurfaceCount() const {
    return m_ReleasedPresentationSurfaceCount.load();
}
bool EngineHost::LastPickCpuCandidateForTest() const {
    return m_LastPickCpuCandidate.load();
}
uint32_t EngineHost::LastPick3DObjectCountForTest() const {
    return m_Application
        ? m_Application->LastProductionMeshPickCountForTesting() : 0;
}

void EngineHost::SetHoverPointerForTest(float x, float y, bool inside) {
    std::lock_guard<std::mutex> lock(m_Mutex);
    ++m_HoverState.queryRevision;
    m_HoverState.lastX = x;
    m_HoverState.lastY = y;
    m_HoverState.inside = inside;
}

ViewportHoverStateForTest EngineHost::HoverStateForTest() const {
    std::lock_guard<std::mutex> lock(m_Mutex);
    return ViewportHoverStateForTest{
        m_HoverState.hoverEntityId, m_HoverState.hoverObjectId,
        m_HoverState.hoverFrameId,
        m_HoverState.surfaceGeneration, m_HoverState.sceneGeneration,
        m_HoverState.queryRevision, m_HoverState.lastX, m_HoverState.lastY,
        m_HoverState.inside, m_HoverState.readbackCount,
        m_HoverState.pickPassCount};
}

uint32_t EngineHost::HoverHighlightEntityIdForTest() const {
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_HoverState.hoverEntityId;
}
void EngineHost::SetSelectionSceneIdsForTest(
    const std::vector<uint64_t>& sceneEntityIds) {
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_SelectionSceneIds = sceneEntityIds;
}

uint32_t EngineHost::SelectionHighlightCountForTest() const {
    return m_Application ? m_Application->SelectionHighlightCountForTesting() : 0;
}

bool EngineHost::LastSelectionMaskUsedForTest() const {
    return m_Application && m_Application->LastSelectionMaskUsedForTesting();
}

uint32_t EngineHost::SelectionMaskBuildCountForTest() const {
    return m_Application ? m_Application->SelectionMaskBuildCountForTesting() : 0;
}

bool EngineHost::SharedTextureAvailableForTest() const {
    return m_SharedTextureProducer && m_SharedTextureProducer->IsAvailable();
}

bool EngineHost::ConsumeSharedTextureForTest() {
    return m_SharedTextureProducer &&
           m_SharedTextureProducer->ConsumeForTest();
}

void EngineHost::SimulateSharedTextureDeviceLostForTest() {
    if (m_SharedTextureProducer) {
        m_SharedTextureProducer->SimulateDeviceLostForTest();
    }
}

Engine::Application::ScreenGizmoProbe
EngineHost::ScreenGizmoProbeForTest() const {
    return m_Application ? m_Application->ScreenGizmoProbeForTesting()
                         : Engine::Application::ScreenGizmoProbe{};
}


Engine::Rendering::GraphRetirementTicket
EngineHost::RenderGraphRetirementTicketForTest() const {
    return m_Application
        ? m_Application->GetProductionGraphRetirementTicket()
        : Engine::Rendering::GraphRetirementTicket{};
}
uint32_t EngineHost::ActiveSurfaceLeaseCountForTest() const {
    return m_ActiveSurfaceLeaseCount.load();
}

uint64_t EngineHost::PickLeaseAcquireCountForTest() const {
    return m_PickLeaseAcquireCount.load();
}

uint64_t EngineHost::PickLeaseReleaseCountForTest() const {
    return m_PickLeaseReleaseCount.load();
}

bool EngineHost::AcquireActiveSurfaceLease(
    uint64_t& surfaceGeneration, Engine::OpenGLFramebuffer*& surface) noexcept {
    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_PresentationFbo || !m_PresentationTargetValid.load()) return false;
    surface = m_PresentationFbo.get();
    surfaceGeneration = m_ViewportRuntime.SurfaceGeneration();
    m_ActiveSurfaceLeaseCount.fetch_add(1, std::memory_order_acq_rel);
    m_PickLeaseAcquireCount.fetch_add(1, std::memory_order_acq_rel);
    return true;
}

void EngineHost::ReleaseActiveSurfaceLease() noexcept {
    m_ActiveSurfaceLeaseCount.fetch_sub(1, std::memory_order_acq_rel);
    m_PickLeaseReleaseCount.fetch_add(1, std::memory_order_acq_rel);
}

void EngineHost::PollRetiredPresentationSurfaces() noexcept {
    if (m_RetiredPresentationSurfaces.empty() || !m_GraphicsFactory) return;
    GladGLContext& gl = m_GraphicsFactory->GetGLContext();
    for (auto it = m_RetiredPresentationSurfaces.begin();
         it != m_RetiredPresentationSurfaces.end();) {
        if (!it->fenceSignaled) {
            if (!it->fence && !TestFailure("EDITOR_BRIDGE_FAIL_SURFACE_FENCE")) {
                it->fence = gl.FenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
                if (it->fence) gl.Flush();
            }
            if (it->fence &&
                !TestFailure("EDITOR_BRIDGE_FORCE_SURFACE_FENCE_UNSIGNALED")) {
                const GLenum status = gl.ClientWaitSync(
                    static_cast<GLsync>(it->fence), 0, 0);
                if (status == GL_ALREADY_SIGNALED ||
                    status == GL_CONDITION_SATISFIED) {
                    gl.DeleteSync(static_cast<GLsync>(it->fence));
                    it->fence = nullptr;
                    it->fenceSignaled = true;
                    it->fenceQueryFailed = false;
                    it->gpuReferences = 0;
                } else if (status == GL_WAIT_FAILED) {
                    gl.DeleteSync(static_cast<GLsync>(it->fence));
                    it->fence = nullptr;
                    it->fenceQueryFailed = true;
                }
            }
        }
        if (it->renderGraphReferences != 0 && m_Application) {
            const auto ticket = m_Application->GetProductionGraphRetirementTicket();
            if (ticket.completed &&
                ticket.surface_generation == it->surfaceGeneration) {
                it->renderGraphReferences = 0;
            }
        }
        if (it->fenceSignaled && it->cpuReferences == 0 &&
            it->gpuReferences == 0 && it->readbackReferences == 0 &&
            it->renderGraphReferences == 0) {
            const uint64_t releasedGeneration = it->surfaceGeneration;
            it = m_RetiredPresentationSurfaces.erase(it);
            ++m_ReleasedPresentationSurfaceCount;
            ENGINE_HOST_SURFACE_DEBUG_LOG(
                "SURFACE_OLD_RESOURCE_RELEASED old_generation={} "
                "retired_count={} fence_status=Signaled",
                releasedGeneration, m_RetiredPresentationSurfaces.size());
        } else {
            ++it;
        }
    }
}

void EngineHost::DrainRetiredPresentationSurfacesForShutdown() noexcept {
    if (m_RetiredPresentationSurfaces.empty() || !m_GraphicsFactory) return;
    GladGLContext& gl = m_GraphicsFactory->GetGLContext();
    for (auto& retired : m_RetiredPresentationSurfaces) {
        if (!retired.fenceSignaled && retired.fence) {
            const GLenum status =
                TestFailure("EDITOR_BRIDGE_FORCE_SURFACE_FENCE_UNSIGNALED")
                    ? GL_TIMEOUT_EXPIRED
                    : gl.ClientWaitSync(static_cast<GLsync>(retired.fence),
                                        GL_SYNC_FLUSH_COMMANDS_BIT, 1000000000ull);
            if (status == GL_ALREADY_SIGNALED ||
                status == GL_CONDITION_SATISFIED) {
                retired.fenceSignaled = true;
                retired.gpuReferences = 0;
            }
            gl.DeleteSync(static_cast<GLsync>(retired.fence));
            retired.fence = nullptr;
        }
        if (retired.fenceSignaled && retired.cpuReferences == 0 &&
            retired.gpuReferences == 0 && retired.readbackReferences == 0 &&
            retired.renderGraphReferences == 0) {
            ++m_ReleasedPresentationSurfaceCount;
        } else if (retired.fbo) {
            retired.fbo->Abandon();
        }
    }
    m_RetiredPresentationSurfaces.clear();
}

bool EngineHost::CommitPresentationSurface(
    std::unique_ptr<Engine::OpenGLFramebuffer> candidate,
    const PendingViewportSize& request) {
    if (!candidate || !m_GraphicsFactory) return false;
    void* fence = nullptr;
    if (!TestFailure("EDITOR_BRIDGE_FAIL_SURFACE_FENCE")) {
        GladGLContext& gl = m_GraphicsFactory->GetGLContext();
        fence = gl.FenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        if (fence) gl.Flush();
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    auto open = m_ViewportRuntime.FindOpen(ViewportRequestKind::Resize);
    if (!m_ViewportRuntime.CanAcceptRequests() || !open.has_value() ||
        open->request_sequence != request.requestSequence ||
        m_ViewportRuntime.SurfaceGeneration() != request.surfaceGeneration) {
        if (fence) {
            GladGLContext& gl = m_GraphicsFactory->GetGLContext();
            gl.DeleteSync(static_cast<GLsync>(fence));
        }
        return false;
    }
    if (TestFailure("EDITOR_BRIDGE_FAIL_SURFACE_REQUEST_STALE")) {
        if (fence) {
            GladGLContext& gl = m_GraphicsFactory->GetGLContext();
            gl.DeleteSync(static_cast<GLsync>(fence));
        }
        return false;
    }
    auto retired = std::make_unique<RetiredPresentationSurface>();
    retired->fbo = std::move(m_PresentationFbo);
    retired->surfaceGeneration = request.surfaceGeneration;
    retired->fence = fence;
    retired->gpuReferences = 1;
    retired->renderGraphReferences = 0;
    if (m_Application && m_Application->ProductionUseRenderGraph()) {
        const auto ticket = m_Application->GetProductionGraphRetirementTicket();
        if (ticket.execution_id != 0 &&
            ticket.surface_generation == request.surfaceGeneration &&
            !ticket.completed) {
            retired->renderGraphReferences = 1;
        }
    }
    const uint64_t oldGeneration = request.surfaceGeneration;
    const uint64_t newGeneration = m_ViewportRuntime.SurfaceGeneration() + 1;
    const char* fenceStatus = fence ? "Inserted" : "Pending";
    m_PresentationFbo = std::move(candidate);
    m_ViewportRuntime.AdvanceSurfaceGeneration();
    m_RetiredPresentationSurfaces.push_back(std::move(*retired));
    m_InvalidatePickForThisFrame = true;
    m_HoverState.inside = false;
    m_HoverState.hoverEntityId = 0;
                m_HoverState.hoverObjectId = 0;
    ENGINE_HOST_SURFACE_DEBUG_LOG(
        "SURFACE_ATOMIC_COMMIT request_sequence={} viewport_id={} "
        "old_generation={} new_generation={} commit_status=Completed "
        "retired_count={} fence_status={}",
        request.requestSequence, request.viewportId, oldGeneration,
        newGeneration, m_RetiredPresentationSurfaces.size(), fenceStatus);
    ENGINE_HOST_SURFACE_DEBUG_LOG(
        "SURFACE_GENERATION_ADVANCED request_sequence={} old_generation={} "
        "new_generation={}",
        request.requestSequence, oldGeneration, newGeneration);
    ENGINE_HOST_SURFACE_DEBUG_LOG(
        "SURFACE_OLD_RESOURCE_RETIRED request_sequence={} old_generation={} "
        "retired_count={} fence_status={}",
        request.requestSequence, oldGeneration,
        m_RetiredPresentationSurfaces.size(), fenceStatus);
    return true;
}

int32_t EngineHost::ApplyPendingViewportSize(RuntimeResult* result) {
    PollRetiredPresentationSurfaces();
    PendingViewportSize pending;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_PendingViewportSize.active) return 0;
        pending = m_PendingViewportSize;
        m_PendingViewportSize = PendingViewportSize{};
    }
    if (!m_PresentationFbo) return 0;

    const uint32_t oldWidth = m_PresentationFbo->GetWidth();
    const uint32_t oldHeight = m_PresentationFbo->GetHeight();
    if (!pending.forceRecreate && pending.width == oldWidth &&
        pending.height == oldHeight && m_PresentationTargetValid.load()) {
        m_ViewportRuntime.Complete(pending.requestSequence, pending.viewportId,
            pending.surfaceGeneration, pending.sceneGeneration,
            ViewportCompletionStatus::Completed);
        return 0;
    }

    const bool injectedFailure = TestFailure("EDITOR_BRIDGE_FAIL_VIEWPORT_RESIZE");
    std::unique_ptr<Engine::OpenGLFramebuffer> candidate;
    bool candidateValid = !injectedFailure;
    bool candidateCreated = false;
    bool debugInjectedCandidateFailure = false;
    if (candidateValid) {
        candidate = std::make_unique<Engine::OpenGLFramebuffer>(
            m_GraphicsFactory->GetGLContext());
        candidateCreated = true;
        ENGINE_HOST_SURFACE_DEBUG_LOG(
            "SURFACE_CANDIDATE_CREATED request_sequence={} viewport_id={} "
            "old_generation={} candidate={}x{}",
            pending.requestSequence, pending.viewportId,
            pending.surfaceGeneration, pending.width, pending.height);
        const bool resized = candidate->Resize(pending.width, pending.height);
        candidateValid = resized &&
            candidate->IsValid() && candidate->HasPickTexture() &&
            candidate->GetColorTextureID() != 0 &&
            candidate->GetWidth() == pending.width &&
            candidate->GetHeight() == pending.height;
#if ENGINE_HOST_DEBUG_CONTROL
        if (resized && !m_DebugFailCandidateOnceConsumed &&
            m_FrameId.load() >= kDebugFailCandidateMinFrames &&
            DebugControlFlag(kDebugFailCandidateOnce)) {
            m_DebugFailCandidateOnceConsumed = true;
            debugInjectedCandidateFailure = true;
            candidateValid = false;
        }
#endif
        ENGINE_HOST_SURFACE_DEBUG_LOG(
            "SURFACE_CANDIDATE_VALIDATED request_sequence={} viewport_id={} "
            "old_generation={} candidate_created={} candidate_validated={}",
            pending.requestSequence, pending.viewportId,
            pending.surfaceGeneration, candidateCreated ? 1 : 0,
            candidateValid ? 1 : 0);
    }

    if (!candidateValid) {
        candidate.reset();
        m_ReadbackVerified = false;
        // The candidate was never published. The previous presentation target
        // is still intact and remains the only valid surface for pick/retry.
        m_PresentationTargetValid = true;
        bool rearmed = false;
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            if (!debugInjectedCandidateFailure &&
                m_ViewportResizeRetries < kMaxViewportResizeRetries) {
                ++m_ViewportResizeRetries;
                if (!m_PendingViewportSize.active) {
                    m_PendingViewportSize = pending;
                    rearmed = true;
                }
            } else {
                m_ViewportResizeRetries = 0;
            }
        }
        m_ViewportRuntime.Complete(pending.requestSequence, pending.viewportId,
            pending.surfaceGeneration, pending.sceneGeneration,
            ViewportCompletionStatus::Failed);
#if ENGINE_HOST_DEBUG_CONTROL
        if (debugInjectedCandidateFailure) {
            ENGINE_HOST_SURFACE_DEBUG_LOG(
                "SURFACE_CANDIDATE_INJECTED_FAILURE request_sequence={} "
                "viewport_id={} old_generation={} new_generation={} "
                "candidate_created={} candidate_validated=0 "
                "active_surface_preserved=1 commit_status=Failed "
                "retired_count={} fence=NotRequired",
                pending.requestSequence, pending.viewportId,
                pending.surfaceGeneration, pending.surfaceGeneration,
                candidateCreated ? 1 : 0, m_RetiredPresentationSurfaces.size());
        }
#endif
        if (result) {
            FillRejectedResult(result, ENGINE_HOST_STATUS_GL_FAILED,
                ENGINE_HOST_STAGE_FBO,
                injectedFailure
                    ? "viewport resize failed (injected); no frame is published"
                    : debugInjectedCandidateFailure
                    ? "viewport resize candidate failed (debug injection); the old target is retained"
                    : "viewport resize candidate failed; the old target is retained and no frame is published");
        }
        (void)rearmed;
        return 1;
    }

    const bool committed = CommitPresentationSurface(std::move(candidate), pending);
    if (!committed) {
        m_ViewportRuntime.Complete(pending.requestSequence, pending.viewportId,
            pending.surfaceGeneration, pending.sceneGeneration,
            ViewportCompletionStatus::Stale);
        return 0;
    }
    m_ReadbackVerified = false;
    m_PresentationTargetValid = true;
    CancelAsyncPresentationReadback(false);
    // v1.41: re-register the shared texture at the committed size while the GL
    // context is current. A successful resize bumps the producer generation; a
    // failed one drops the producer so the next op-92 probe recreates it.
    if (m_SharedTextureProducer) {
        const bool resized =
            m_GraphicsFactory && m_SharedTextureProducer->IsAvailable() &&
            m_SharedTextureProducer->Resize(
                m_GraphicsFactory->GetGLContext(),
                m_PresentationFbo->GetWidth(),
                m_PresentationFbo->GetHeight());
        if (!resized) {
            if (m_SharedTextureProducer) {
                m_SharedTextureGenerationBase +=
                    m_SharedTextureProducer->Generation();
            }
            m_SharedTextureProducer.reset();
            m_SharedTextureProbeAttempted = false;
        }
    }
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_ViewportResizeRetries = 0;
        m_InvalidatePickForThisFrame = true;
    }
    m_ViewportRuntime.Complete(pending.requestSequence, pending.viewportId,
        m_ViewportRuntime.SurfaceGeneration(), pending.sceneGeneration,
        ViewportCompletionStatus::Completed);
    return 0;
}
int32_t EngineHost::GetViewportPickDetail(float x, float y,
                                          ViewportPickDetailV1* out) {
    if (!out || out->struct_size != sizeof(ViewportPickDetailV1)) return -1;
    *out = ViewportPickDetailV1{};
    out->struct_size = sizeof(ViewportPickDetailV1);
    out->version = 1;
    out->frame_id = m_FrameId.load();

    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_Application || !m_Session || !m_PresentationFbo) return 0;
    Engine::Scene* scene = PresentationScene();
    if (!scene) return 0;
    Engine::Vec3 origin{};
    Engine::Vec3 direction{};
    if (!BuildViewportPickRay(x, y, &origin, &direction)) return 0;

    float bestT = std::numeric_limits<float>::max();
    Engine::Vec3 bestNormal{};
    uint64_t bestEntity = 0;
    int triangleBudget = 200000;
    for (Engine::GameObject* object : scene->GetAllEntities()) {
        if (triangleBudget <= 0) break;
        if (!object || !object->IsActiveInHierarchy()) continue;
        auto* meshComp = object->GetComponent<Engine::MeshComponent>();
        if (!meshComp || !meshComp->m_Visible || !meshComp->HasMesh())
            continue;
        const auto mesh = meshComp->GetMesh();
        if (!mesh || mesh->GetVertices().empty()) continue;
        const auto& vertices = mesh->GetVertices();
        const auto& indices = mesh->GetIndices();
        if (indices.size() < 3) continue;
        const Engine::Mat4& world = object->GetTransform().GetWorldMatrix();
        const auto toWorld = [&](const Engine::Vertex3D& vertex) {
            return Engine::Vec3{
                world.data[0] * vertex.position.x +
                    world.data[4] * vertex.position.y +
                    world.data[8] * vertex.position.z + world.data[12],
                world.data[1] * vertex.position.x +
                    world.data[5] * vertex.position.y +
                    world.data[9] * vertex.position.z + world.data[13],
                world.data[2] * vertex.position.x +
                    world.data[6] * vertex.position.y +
                    world.data[10] * vertex.position.z + world.data[14]};
        };
        for (size_t i = 0; i + 2 < indices.size(); i += 3) {
            if (--triangleBudget <= 0) break;
            const uint32_t i0 = indices[i];
            const uint32_t i1 = indices[i + 1];
            const uint32_t i2 = indices[i + 2];
            if (i0 >= vertices.size() || i1 >= vertices.size() ||
                i2 >= vertices.size()) {
                continue;
            }
            const Engine::Vec3 a = toWorld(vertices[i0]);
            const Engine::Vec3 b = toWorld(vertices[i1]);
            const Engine::Vec3 c = toWorld(vertices[i2]);
            const Engine::Vec3 edge1 = b - a;
            const Engine::Vec3 edge2 = c - a;
            const Engine::Vec3 p = Engine::Vec3::Cross(direction, edge2);
            const float det = Engine::Vec3::Dot(edge1, p);
            if (std::fabs(det) < 1e-7f) continue;
            const float invDet = 1.0f / det;
            const Engine::Vec3 s = origin - a;
            const float u = Engine::Vec3::Dot(s, p) * invDet;
            if (u < 0.0f || u > 1.0f) continue;
            const Engine::Vec3 q = Engine::Vec3::Cross(s, edge1);
            const float v = Engine::Vec3::Dot(direction, q) * invDet;
            if (v < 0.0f || u + v > 1.0f) continue;
            const float t = Engine::Vec3::Dot(edge2, q) * invDet;
            if (t <= 1e-4f || t >= bestT) continue;
            bestT = t;
            bestEntity = object->GetID();
            bestNormal = Engine::Vec3::Normalize(Engine::Vec3::Cross(edge1, edge2));
            if (Engine::Vec3::Dot(bestNormal, direction) > 0.0f) {
                bestNormal = Engine::Vec3{-bestNormal.x, -bestNormal.y,
                                          -bestNormal.z};
            }
        }
    }

    if (bestEntity == 0) return 0;
    out->entity_id = bestEntity;
    out->hit_x = origin.x + direction.x * bestT;
    out->hit_y = origin.y + direction.y * bestT;
    out->hit_z = origin.z + direction.z * bestT;
    out->normal_x = bestNormal.x;
    out->normal_y = bestNormal.y;
    out->normal_z = bestNormal.z;
    out->distance = bestT;
    out->valid = 1;
    return 0;
}

int32_t EngineHost::GetViewportSnapDetail(float x, float y,
                                          ViewportSnapDetailV1* out) {
    if (!out || out->struct_size != sizeof(ViewportSnapDetailV1)) return -1;
    *out = ViewportSnapDetailV1{};
    out->struct_size = sizeof(ViewportSnapDetailV1);
    out->version = 1;
    out->frame_id = m_FrameId.load();

    ViewportPickDetailV1 pick{};
    pick.struct_size = sizeof(pick);
    if (GetViewportPickDetail(x, y, &pick) != 0 || pick.valid == 0)
        return 0;

    std::lock_guard<std::mutex> lock(m_Mutex);
    Engine::Scene* scene = PresentationScene();
    if (!scene) return 0;
    Engine::GameObject* object = scene->FindByID(
        static_cast<uint32_t>(pick.entity_id));
    if (!object) return 0;
    auto* meshComp = object->GetComponent<Engine::MeshComponent>();
    if (!meshComp || !meshComp->HasMesh()) return 0;
    const auto mesh = meshComp->GetMesh();
    if (!mesh || mesh->GetVertices().empty()) return 0;

    const Engine::Mat4& world = object->GetTransform().GetWorldMatrix();
    const auto toWorld = [&](const Engine::Vec3& p) {
        return Engine::Vec3{
            world.data[0] * p.x + world.data[4] * p.y +
                world.data[8] * p.z + world.data[12],
            world.data[1] * p.x + world.data[5] * p.y +
                world.data[9] * p.z + world.data[13],
            world.data[2] * p.x + world.data[6] * p.y +
                world.data[10] * p.z + world.data[14]};
    };
    const Engine::Vec3 hit{pick.hit_x, pick.hit_y, pick.hit_z};

    const auto toWorldDirection = [&](const Engine::Vec3& n) {
        const Engine::Vec3 worldNormal{
            world.data[0] * n.x + world.data[4] * n.y + world.data[8] * n.z,
            world.data[1] * n.x + world.data[5] * n.y + world.data[9] * n.z,
            world.data[2] * n.x + world.data[6] * n.y + world.data[10] * n.z};
        const float lengthSq = Engine::Vec3::Dot(worldNormal, worldNormal);
        if (lengthSq < 1e-8f) return Engine::Vec3{0.0f, 1.0f, 0.0f};
        const float inv = 1.0f / std::sqrt(lengthSq);
        return Engine::Vec3{worldNormal.x * inv, worldNormal.y * inv,
                            worldNormal.z * inv};
    };

    Engine::Vec3 nearestVertex{};
    Engine::Vec3 nearestVertexNormal{0.0f, 1.0f, 0.0f};
    float vertexDistance = std::numeric_limits<float>::max();
    for (const auto& vertex : mesh->GetVertices()) {
        const Engine::Vec3 worldVertex = toWorld(vertex.position);
        const Engine::Vec3 offset = worldVertex - hit;
        const float distance = Engine::Vec3::Dot(offset, offset);
        if (distance < vertexDistance) {
            vertexDistance = distance;
            nearestVertex = worldVertex;
            nearestVertexNormal = toWorldDirection(vertex.normal);
        }
    }

    Engine::Vec3 nearestEdgeA{};
    Engine::Vec3 nearestEdgeB{};
    Engine::Vec3 nearestEdgePoint{};
    float edgeDistance = std::numeric_limits<float>::max();
    const auto& indices = mesh->GetIndices();
    const auto& vertices = mesh->GetVertices();
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        const uint32_t ids[3] = {indices[i], indices[i + 1], indices[i + 2]};
        if (ids[0] >= vertices.size() || ids[1] >= vertices.size() ||
            ids[2] >= vertices.size()) {
            continue;
        }
        const Engine::Vec3 tri[3] = {toWorld(vertices[ids[0]].position),
                                     toWorld(vertices[ids[1]].position),
                                     toWorld(vertices[ids[2]].position)};
        for (int e = 0; e < 3; ++e) {
            const Engine::Vec3 a = tri[e];
            const Engine::Vec3 b = tri[(e + 1) % 3];
            const Engine::Vec3 ab = b - a;
            const float lengthSq = Engine::Vec3::Dot(ab, ab);
            if (lengthSq < 1e-8f) continue;
            float t = Engine::Vec3::Dot(hit - a, ab) / lengthSq;
            t = std::clamp(t, 0.0f, 1.0f);
            const Engine::Vec3 point = a + ab * t;
            const Engine::Vec3 offset = point - hit;
            const float distance = Engine::Vec3::Dot(offset, offset);
            if (distance < edgeDistance) {
                edgeDistance = distance;
                nearestEdgeA = a;
                nearestEdgeB = b;
                nearestEdgePoint = point;
            }
        }
    }

    out->entity_id = pick.entity_id;
    out->hit_x = pick.hit_x;
    out->hit_y = pick.hit_y;
    out->hit_z = pick.hit_z;
    out->normal_x = pick.normal_x;
    out->normal_y = pick.normal_y;
    out->normal_z = pick.normal_z;
    out->vertex_x = nearestVertex.x;
    out->vertex_y = nearestVertex.y;
    out->vertex_z = nearestVertex.z;
    out->edge_ax = nearestEdgeA.x;
    out->edge_ay = nearestEdgeA.y;
    out->edge_az = nearestEdgeA.z;
    out->edge_bx = nearestEdgeB.x;
    out->edge_by = nearestEdgeB.y;
    out->edge_bz = nearestEdgeB.z;
    out->face_x = nearestEdgePoint.x;
    out->face_y = nearestEdgePoint.y;
    out->face_z = nearestEdgePoint.z;
    out->vertex_normal_x = nearestVertexNormal.x;
    out->vertex_normal_y = nearestVertexNormal.y;
    out->vertex_normal_z = nearestVertexNormal.z;
    out->distance = pick.distance;
    out->snap_kind = vertexDistance <= edgeDistance ? 1u : 2u;
    out->valid = 1;
    return 0;
}

bool EngineHost::BuildViewportPickRay(float x, float y,
                                      Engine::Vec3* origin,
                                      Engine::Vec3* direction) const {
    if (!origin || !direction || !m_Application || !m_PresentationFbo)
        return false;
    const float width = static_cast<float>(m_PresentationFbo->GetWidth());
    const float height = static_cast<float>(m_PresentationFbo->GetHeight());
    if (width <= 0.0f || height <= 0.0f) return false;

    // v1.34: in quad layout each pane has its own camera and its own NDC box.
    // Every CPU ray (broadphase, pick detail, snap detail) must use the pane
    // under the pointer, not the live view aspect, or an off-axis pane reports
    // hits from the wrong camera.
    float paneX = 0.0f;
    float paneY = 0.0f;
    float paneWidth = width;
    float paneHeight = height;
    float localX = x;
    float localY = y;
    const Engine::EditorCamera* camera =
        m_Application->GetProduction3DCamera();
    const int32_t layout = m_ViewportLayout.load();
    if (layout != ENGINE_HOST_VIEWPORT_LAYOUT_SINGLE) {
        const int32_t slot = PaneAtPoint(x, y, static_cast<int32_t>(width),
                                         static_cast<int32_t>(height));
        int32_t rectX = 0;
        int32_t rectY = 0;
        int32_t rectWidth = 0;
        int32_t rectHeight = 0;
        PaneRect(slot, layout, static_cast<int32_t>(width),
                 static_cast<int32_t>(height), &rectX, &rectY, &rectWidth,
                 &rectHeight);
        paneX = static_cast<float>(rectX);
        paneY = static_cast<float>(rectY);
        paneWidth = static_cast<float>(rectWidth);
        paneHeight = static_cast<float>(rectHeight);
        localX = x - paneX;
        localY = y - paneY;
        if (slot > 1) {
            const size_t index = static_cast<size_t>(slot - 1);
            if (m_ViewportSlotCameras[index])
                camera = m_ViewportSlotCameras[index].get();
        }
    }
    if (!camera || paneWidth <= 0.0f || paneHeight <= 0.0f) return false;

    const float ndcX = 2.0f * localX / paneWidth - 1.0f;
    const float ndcY = 1.0f - 2.0f * localY / paneHeight;
    const float aspect = paneWidth / paneHeight;
    const Engine::Vec3 focus = camera->GetFocusPoint();
    const Engine::Vec3 forward = camera->GetForwardVector();
    const Engine::Vec3 right = camera->GetRightVector();
    const Engine::Vec3 up = camera->GetUpVector();
    const float distance = camera->GetDistance();

    Engine::Vec3 rayOrigin(
        focus.x - forward.x * distance,
        focus.y - forward.y * distance,
        focus.z - forward.z * distance);
    Engine::Vec3 rayDirection = forward;
    if (camera->GetProjectionType() ==
        Engine::CameraProjectionType::Orthographic) {
        const float halfHeight = camera->GetOrthographicSize();
        rayOrigin = Engine::Vec3(
            rayOrigin.x + right.x * ndcX * halfHeight * aspect +
                             up.x * ndcY * halfHeight,
            rayOrigin.y + right.y * ndcX * halfHeight * aspect +
                             up.y * ndcY * halfHeight,
            rayOrigin.z + right.z * ndcX * halfHeight * aspect +
                             up.z * ndcY * halfHeight);
    } else {
        const float halfFov =
            camera->GetFieldOfView() * 3.14159265358979323846f / 360.0f;
        const float tanHalf = std::tan(halfFov);
        rayDirection = Engine::Vec3(
            forward.x + right.x * ndcX * tanHalf * aspect +
                        up.x * ndcY * tanHalf,
            forward.y + right.y * ndcX * tanHalf * aspect +
                        up.y * ndcY * tanHalf,
            forward.z + right.z * ndcX * tanHalf * aspect +
                        up.z * ndcY * tanHalf);
        const float length = std::sqrt(rayDirection.x * rayDirection.x +
                                       rayDirection.y * rayDirection.y +
                                       rayDirection.z * rayDirection.z);
        if (length > 0.00001f) {
            rayDirection.x /= length;
            rayDirection.y /= length;
            rayDirection.z /= length;
        }
    }
    *origin = rayOrigin;
    *direction = rayDirection;
    return true;
}

bool EngineHost::AnyMeshUnderPickRay(float x, float y) const {
    if (!m_Application || !m_Session || !m_PresentationFbo) return false;
    Engine::Scene* scene = PresentationScene();
    if (!scene) return false;
    Engine::Vec3 origin{};
    Engine::Vec3 direction{};
    if (!BuildViewportPickRay(x, y, &origin, &direction)) return false;

    for (Engine::GameObject* object : scene->GetAllEntities()) {
        if (!object || !object->IsActiveInHierarchy()) continue;
        auto* meshComp = object->GetComponent<Engine::MeshComponent>();
        if (!meshComp || !meshComp->m_Visible || !meshComp->HasMesh())
            continue;
        const auto mesh = meshComp->GetMesh();
        if (!mesh || mesh->GetVertices().empty()) continue;

        float minX = std::numeric_limits<float>::max();
        float minY = std::numeric_limits<float>::max();
        float minZ = std::numeric_limits<float>::max();
        float maxX = std::numeric_limits<float>::lowest();
        float maxY = std::numeric_limits<float>::lowest();
        float maxZ = std::numeric_limits<float>::lowest();
        for (const auto& vertex : mesh->GetVertices()) {
            minX = std::min(minX, vertex.position.x);
            minY = std::min(minY, vertex.position.y);
            minZ = std::min(minZ, vertex.position.z);
            maxX = std::max(maxX, vertex.position.x);
            maxY = std::max(maxY, vertex.position.y);
            maxZ = std::max(maxZ, vertex.position.z);
        }
        const Engine::Mat4& world = object->GetTransform().GetWorldMatrix();
        float worldMinX = std::numeric_limits<float>::max();
        float worldMinY = std::numeric_limits<float>::max();
        float worldMinZ = std::numeric_limits<float>::max();
        float worldMaxX = std::numeric_limits<float>::lowest();
        float worldMaxY = std::numeric_limits<float>::lowest();
        float worldMaxZ = std::numeric_limits<float>::lowest();
        for (int corner = 0; corner < 8; ++corner) {
            const float lx = (corner & 1) ? maxX : minX;
            const float ly = (corner & 2) ? maxY : minY;
            const float lz = (corner & 4) ? maxZ : minZ;
            const float wx = world.data[0] * lx + world.data[4] * ly +
                             world.data[8] * lz + world.data[12];
            const float wy = world.data[1] * lx + world.data[5] * ly +
                             world.data[9] * lz + world.data[13];
            const float wz = world.data[2] * lx + world.data[6] * ly +
                             world.data[10] * lz + world.data[14];
            worldMinX = std::min(worldMinX, wx);
            worldMinY = std::min(worldMinY, wy);
            worldMinZ = std::min(worldMinZ, wz);
            worldMaxX = std::max(worldMaxX, wx);
            worldMaxY = std::max(worldMaxY, wy);
            worldMaxZ = std::max(worldMaxZ, wz);
        }

        float tMin = 0.0f;
        float tMax = std::numeric_limits<float>::max();
        auto slab = [&](float originAxis, float directionAxis,
                        float minAxis, float maxAxis) {
            if (std::abs(directionAxis) < 1e-6f)
                return originAxis >= minAxis && originAxis <= maxAxis;
            float t1 = (minAxis - originAxis) / directionAxis;
            float t2 = (maxAxis - originAxis) / directionAxis;
            if (t1 > t2) std::swap(t1, t2);
            tMin = std::max(tMin, t1);
            tMax = std::min(tMax, t2);
            return tMax >= tMin;
        };
        if (slab(origin.x, direction.x, worldMinX, worldMaxX) &&
            slab(origin.y, direction.y, worldMinY, worldMaxY) &&
            slab(origin.z, direction.z, worldMinZ, worldMaxZ))
            return true;
    }
    return false;
}

bool EngineHost::AnyMeshInPickRegion(const PickFrameRequest& request) const {
    if (!m_Session || !PresentationScene()) return false;
    // v1.34/v1.40: a region can span several panes with different cameras. The
    // CPU projection can only prove absence for the live camera, so in any
    // multi-pane layout stay conservative and let the per-pane Object-ID pass
    // decide.
    if (m_ViewportLayout.load() != ENGINE_HOST_VIEWPORT_LAYOUT_SINGLE)
        return true;
    Engine::Scene* scene = PresentationScene();
    float viewProjection[16]{};
    if (!m_Session->GetEditorViewProjection(viewProjection)) {
        // Without a camera matrix we cannot prove absence; keep the GPU pass
        // enabled so partial/occluding meshes are never dropped by mistake.
        return true;
    }
    const int width = PresentationTargetWidth();
    const int height = PresentationTargetHeight();
    if (width <= 0 || height <= 0) return false;
    const float rx0 = std::min(request.rx0, request.rx1);
    const float ry0 = std::min(request.ry0, request.ry1);
    const float rx1 = std::max(request.rx0, request.rx1);
    const float ry1 = std::max(request.ry0, request.ry1);
    if (rx1 <= rx0 || ry1 <= ry0) return false;

    for (Engine::GameObject* object : scene->GetAllEntities()) {
        if (!object || !object->IsActiveInHierarchy()) continue;
        auto* meshComp = object->GetComponent<Engine::MeshComponent>();
        if (!meshComp || !meshComp->m_Visible || !meshComp->HasMesh())
            continue;
        const auto mesh = meshComp->GetMesh();
        if (!mesh || mesh->GetVertices().empty()) continue;

        float minX = std::numeric_limits<float>::max();
        float minY = std::numeric_limits<float>::max();
        float minZ = std::numeric_limits<float>::max();
        float maxX = std::numeric_limits<float>::lowest();
        float maxY = std::numeric_limits<float>::lowest();
        float maxZ = std::numeric_limits<float>::lowest();
        for (const auto& vertex : mesh->GetVertices()) {
            minX = std::min(minX, vertex.position.x);
            minY = std::min(minY, vertex.position.y);
            minZ = std::min(minZ, vertex.position.z);
            maxX = std::max(maxX, vertex.position.x);
            maxY = std::max(maxY, vertex.position.y);
            maxZ = std::max(maxZ, vertex.position.z);
        }
        const Engine::Mat4& world = object->GetTransform().GetWorldMatrix();
        float screenMinX = std::numeric_limits<float>::max();
        float screenMinY = std::numeric_limits<float>::max();
        float screenMaxX = std::numeric_limits<float>::lowest();
        float screenMaxY = std::numeric_limits<float>::lowest();
        for (int corner = 0; corner < 8; ++corner) {
            const float lx = (corner & 1) ? maxX : minX;
            const float ly = (corner & 2) ? maxY : minY;
            const float lz = (corner & 4) ? maxZ : minZ;
            const float wx = world.data[0] * lx + world.data[4] * ly +
                             world.data[8] * lz + world.data[12];
            const float wy = world.data[1] * lx + world.data[5] * ly +
                             world.data[9] * lz + world.data[13];
            const float wz = world.data[2] * lx + world.data[6] * ly +
                             world.data[10] * lz + world.data[14];
            const float cx = viewProjection[0] * wx +
                             viewProjection[4] * wy +
                             viewProjection[8] * wz + viewProjection[12];
            const float cy = viewProjection[1] * wx +
                             viewProjection[5] * wy +
                             viewProjection[9] * wz + viewProjection[13];
            const float cw = viewProjection[3] * wx +
                             viewProjection[7] * wy +
                             viewProjection[11] * wz + viewProjection[15];
            if (cw <= 0.0f) return true; // conservative across the near plane
            const float sx = (cx / cw + 1.0f) * 0.5f * width;
            const float sy = (1.0f - cy / cw) * 0.5f * height;
            screenMinX = std::min(screenMinX, sx);
            screenMinY = std::min(screenMinY, sy);
            screenMaxX = std::max(screenMaxX, sx);
            screenMaxY = std::max(screenMaxY, sy);
        }
        if (screenMaxX >= rx0 && screenMinX <= rx1 &&
            screenMaxY >= ry0 && screenMinY <= ry1)
            return true;
    }
    return false;
}

void EngineHost::ServicePickRequestForFrame() noexcept {
    // Slice E：清除"本帧 resize"标记（无论是否有 pending pick）。
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_InvalidatePickForThisFrame = false;
    }
    PickFrameRequest request;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (!m_PickFrameRequest.active) return;
        request = m_PickFrameRequest;
        m_PickFrameRequest = PickFrameRequest{};
    }

    if (request.regionPick) {
        ServiceRegionPickRequestForFrame(request);
        return;
    }

    PickResultPacket packet{};
    packet.struct_size = static_cast<uint32_t>(sizeof(PickResultPacket));
    packet.frame_id = request.frameId;
    packet.request_id = request.requestId;
    packet.entity_id = 0;
    // v1.4：非 HIT 一律写 NONE —— "没有索引"必须是显式状态，
    // 不能被读成"索引 0"（0 是合法的第一个实体）。
    packet.entity_index = ENGINE_HOST_PICK_INDEX_NONE;
    ViewportCompletionStatus completionStatus = ViewportCompletionStatus::Completed;

    if (request.invalidatedByResize) {
        packet.status = ENGINE_HOST_PICK_NOT_READY;
        completionStatus = ViewportCompletionStatus::Stale;
    } else if (!m_PresentationTargetValid.load()) {
        packet.status = ENGINE_HOST_PICK_NOT_READY;
        completionStatus = ViewportCompletionStatus::Failed;
    } else {
        uint64_t leaseGeneration = 0;
        Engine::OpenGLFramebuffer* surface = nullptr;
        const bool leased = AcquireActiveSurfaceLease(leaseGeneration, surface);
        if (!leased || !surface) {
            packet.status = ENGINE_HOST_PICK_NOT_READY;
            completionStatus = ViewportCompletionStatus::Failed;
        } else {
            const Engine::OpenGLFramebuffer::PickReadback readback =
                surface->ReadPickPixel(request.x, request.y, 0.0f, 0.0f);
            const bool stillCurrent =
                m_ViewportRuntime.CanAcceptRequests() &&
                m_ViewportRuntime.SurfaceGeneration() == leaseGeneration &&
                m_PresentationTargetValid.load();
            if (!stillCurrent) {
                packet.status = ENGINE_HOST_PICK_NOT_READY;
                completionStatus = ViewportCompletionStatus::Stale;
            } else {
                switch (readback.status) {
                case Engine::OpenGLFramebuffer::PickReadbackStatus::Hit:
                    packet.status = ENGINE_HOST_PICK_HIT;
                    packet.entity_id = readback.entityId;
                    packet.entity_index = ResolveSceneIndexForEntityId(readback.entityId);
                    break;
                case Engine::OpenGLFramebuffer::PickReadbackStatus::NoHit:
                    packet.status = ENGINE_HOST_PICK_NO_HIT;
                    break;
                case Engine::OpenGLFramebuffer::PickReadbackStatus::OutsideViewport:
                    packet.status = ENGINE_HOST_PICK_OUTSIDE_VIEWPORT;
                    break;
                case Engine::OpenGLFramebuffer::PickReadbackStatus::InvalidCoordinate:
                    packet.status = ENGINE_HOST_PICK_INVALID_COORDINATE;
                    break;
                case Engine::OpenGLFramebuffer::PickReadbackStatus::NotReady:
                default:
                    packet.status = ENGINE_HOST_PICK_NOT_READY;
                    break;
                }
            }
            ReleaseActiveSurfaceLease();
        }
    }
    if (request.requestSequence != 0) {
        m_ViewportRuntime.Complete(request.requestSequence, request.viewportId,
            request.surfaceGeneration, request.sceneGeneration,
            completionStatus);
    }
    if (m_Application) {
        m_Application->SetScreenGizmoAnchor(
            request.x, request.y,
            packet.status == ENGINE_HOST_PICK_HIT);
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_PickResult = packet;
    m_PickResultPresent = true;
    m_PickResultFetched = false;   // 产出即 outstanding，直到被 Fetch 取走
    m_PickResultInvalidated = false;
}

void EngineHost::ServiceRegionPickRequestForFrame(
    const PickFrameRequest& request) noexcept {
    RegionPickResultState state;
    state.header.struct_size = ENGINE_HOST_REGION_PICK_HEADER_BYTES;
    state.header.version = 1;
    state.header.request_sequence = request.requestSequence;
    state.header.viewport_id = request.viewportId;
    state.header.frame_id = request.frameId;
    state.header.surface_generation = request.surfaceGeneration;
    state.header.scene_generation = request.sceneGeneration;
    state.header.status = ENGINE_HOST_REGION_PICK_COMPLETED;
    ViewportCompletionStatus completionStatus = ViewportCompletionStatus::Completed;

    if (request.invalidatedByResize) {
        state.header.status = ENGINE_HOST_REGION_PICK_STALE;
        completionStatus = ViewportCompletionStatus::Stale;
    } else if (!m_PresentationTargetValid.load()) {
        state.header.status = ENGINE_HOST_REGION_PICK_FAILED;
        completionStatus = ViewportCompletionStatus::Failed;
    } else {
        uint64_t leaseGeneration = 0;
        Engine::OpenGLFramebuffer* surface = nullptr;
        const bool leased = AcquireActiveSurfaceLease(leaseGeneration, surface);
        if (!leased || !surface) {
            state.header.status = ENGINE_HOST_REGION_PICK_FAILED;
            completionStatus = ViewportCompletionStatus::Failed;
        } else {
            const int surfaceWidth = static_cast<int>(surface->GetWidth());
            const int surfaceHeight = static_cast<int>(surface->GetHeight());
            const int left = std::max(
                0, std::min(surfaceWidth, static_cast<int>(std::floor(request.rx0))));
            const int top = std::max(
                0, std::min(surfaceHeight, static_cast<int>(std::floor(request.ry0))));
            const int right = std::max(
                left, std::min(surfaceWidth, static_cast<int>(std::ceil(request.rx1))));
            const int bottom = std::max(
                top, std::min(surfaceHeight, static_cast<int>(std::ceil(request.ry1))));

            auto& pixels = m_RegionPickScratch;
            pixels.clear();
            bool readOk = true;
            if (right > left && bottom > top) {
                const auto readback = surface->ReadPickRegion(
                    left, top, right - left, bottom - top, pixels);
                readOk =
                    readback == Engine::OpenGLFramebuffer::PickReadbackStatus::Hit;
            }
            const bool stillCurrent =
                m_ViewportRuntime.CanAcceptRequests() &&
                m_ViewportRuntime.SurfaceGeneration() == leaseGeneration &&
                m_ViewportRuntime.SceneGeneration() == request.sceneGeneration &&
                m_PresentationTargetValid.load();
            if (!stillCurrent) {
                state.header.status = ENGINE_HOST_REGION_PICK_STALE;
                completionStatus = ViewportCompletionStatus::Stale;
            } else if (!readOk) {
                state.header.status = ENGINE_HOST_REGION_PICK_FAILED;
                completionStatus = ViewportCompletionStatus::Failed;
            } else {
                Engine::Scene* scene = PresentationScene();
                if (!scene) {
                    state.header.status = ENGINE_HOST_REGION_PICK_FAILED;
                    completionStatus = ViewportCompletionStatus::Failed;
                } else {
                    ViewportSelectionMask::Shape mask{};
                    mask.kind = static_cast<ViewportSelectionMask::Kind>(
                        request.maskKind);
                    if (mask.kind == ViewportSelectionMask::Kind::Circle) {
                        mask.centerX = request.circleX;
                        mask.centerY = request.circleY;
                        mask.radius = request.circleRadius;
                    } else if (mask.kind == ViewportSelectionMask::Kind::Polygon) {
                        mask.points = request.polygon.data();
                        mask.pointCount = request.polygon.size() / 2;
                    } else {
                        mask.kind = ViewportSelectionMask::Kind::Box;
                        mask.minX = static_cast<float>(left);
                        mask.minY = static_cast<float>(top);
                        mask.maxX = static_cast<float>(right);
                        mask.maxY = static_cast<float>(bottom);
                    }

                    const int regionWidth = right - left;
                    const int regionHeight = bottom - top;
                    std::vector<uint64_t> entities;
                    entities.reserve(pixels.size());
                    for (int row = 0; row < regionHeight; ++row) {
                        // glReadPixels returns bottom-up rows relative to the
                        // readback origin, so row 0 is the *last* canonical scan
                        // line of the region.
                        const float py = static_cast<float>(
                            top + (regionHeight - 1 - row)) + 0.5f;
                        for (int col = 0; col < regionWidth; ++col) {
                            const int32_t objectId =
                                pixels[static_cast<size_t>(row) * regionWidth + col];
                            if (objectId <= 0) continue;
                            const float px = static_cast<float>(left + col) + 0.5f;
                            if (!ViewportSelectionMask::Contains(mask, px, py))
                                continue;
                            Engine::GameObject* object =
                                scene->FindByID(static_cast<uint32_t>(objectId));
                            if (!object) continue;
                            const uint64_t sceneEntityId = object->GetSceneEntityId();
                            if (sceneEntityId == 0) continue;
                            entities.push_back(sceneEntityId);
                        }
                    }
                    std::sort(entities.begin(), entities.end());
                    entities.erase(
                        std::unique(entities.begin(), entities.end()),
                        entities.end());
                    if (entities.size() >
                        static_cast<size_t>(ENGINE_HOST_REGION_PICK_MAX_ENTITIES)) {
                        state.header.status = ENGINE_HOST_REGION_PICK_OVERFLOW;
                        entities.clear();
                    }
                    state.entities = std::move(entities);
                }
            }
            ReleaseActiveSurfaceLease();
        }
    }
    if (request.requestSequence != 0) {
        m_ViewportRuntime.Complete(request.requestSequence, request.viewportId,
            request.surfaceGeneration, request.sceneGeneration,
            completionStatus);
    }
    state.header.total_count = static_cast<uint32_t>(state.entities.size());
    state.header.written_count = 0;
    state.present = true;
    state.fetched = false;
    state.invalidated = false;
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_RegionPickResult = std::move(state);
    m_RegionPickInvalidated = false;
}

int32_t EngineHost::ExecutePendingEdit(PendingEdit& edit) {
    if (!m_Session) {
        edit.state = kPendingEditFailed;
        edit.diagnostic =
            "editor session is not attached; open a project first";
        return -1;
    }
    if (edit.op == ENGINE_HOST_OP_APPLY_SCENE_PROJECTION) {
        uint64_t appliedRevision = 0;
        uint64_t projectionGeneration = 0;
        if (m_Session->ApplySceneProjection(edit.text, &appliedRevision,
                                            &projectionGeneration)) {
            m_ViewportRuntime.AdvanceSceneGeneration();
            InvalidatePickResult("scene projection changed");
            edit.state = kPendingEditExecuted;
            edit.value = static_cast<int32_t>(appliedRevision & 0xFFFFFFFFu);
            return 0;
        }
        edit.state = kPendingEditFailed;
        edit.diagnostic = m_Session->GetLastError().empty()
            ? "scene projection failed" : m_Session->GetLastError();
        return -1;
    }
    if (edit.op == ENGINE_HOST_OP_ASSIGN_SPRITE) {
        if (m_Session->AssignSprite(edit.arg0, edit.arg1)) {
            edit.state = kPendingEditExecuted;
            edit.value = 0;
            return 0;
        }
        const std::string& last = m_Session->GetLastError();
        edit.state = kPendingEditFailed;
        edit.diagnostic = last.empty() ? "assign sprite failed" : last;
        return -1;
    }
    if (edit.op == ENGINE_HOST_OP_PICK) {
        // D3-U2：pending-edit drain 发生在 production render **之前**
        // （PumpOneFrame: DrainPendingEdits -> render）。因此这里只登记
        // "本帧要 pick"，真正的 readback 必须在同一次 PumpOneFrame 的 render
        // 之后由 ServicePickRequestForFrame() 完成 —— 这样 result 才真正
        // 绑定到渲染了 ID 的那一帧（D3-C1/D3-C4）。
        std::lock_guard<std::mutex> lock(m_Mutex);
        m_PickFrameRequest.active = true;
        m_PickFrameRequest.x = edit.fx;
        m_PickFrameRequest.y = edit.fy;
        m_PickFrameRequest.regionPick = edit.regionPick;
        m_PickFrameRequest.rx0 = edit.rx0;
        m_PickFrameRequest.ry0 = edit.ry0;
        m_PickFrameRequest.rx1 = edit.rx1;
        m_PickFrameRequest.ry1 = edit.ry1;
        m_PickFrameRequest.maskKind = edit.maskKind;
        m_PickFrameRequest.circleX = edit.circleX;
        m_PickFrameRequest.circleY = edit.circleY;
        m_PickFrameRequest.circleRadius = edit.circleRadius;
        m_PickFrameRequest.polygon = edit.polygon;
        m_PickFrameRequest.requestId = static_cast<uint64_t>(edit.id);
        m_PickFrameRequest.frameId = edit.frameId;
        m_PickFrameRequest.viewportId = 1;
        m_PickFrameRequest.surfaceGeneration =
            m_ViewportRuntime.SurfaceGeneration();
        m_PickFrameRequest.sceneGeneration =
            m_ViewportRuntime.SceneGeneration();
        m_PickFrameRequest.requestSequence = m_ViewportRuntime.BeginRequest(
            m_PickFrameRequest.viewportId, ViewportRequestKind::Pick,
            m_PickFrameRequest.surfaceGeneration,
            m_PickFrameRequest.sceneGeneration);
        // Slice E：本帧应用了 resize ⇒ 该请求坐标属于旧尺寸空间，必须作废。
        if (m_InvalidatePickForThisFrame) {
            m_PickFrameRequest.invalidatedByResize = true;
        }
        edit.state = kPendingEditExecuted;
        edit.value = 0;
        return 0;
    }
    edit.state = kPendingEditFailed;
    edit.diagnostic = "pending edit op is not a graphics-context op";
    return -1;
}

void EngineHost::DrainPendingEdits() noexcept {
    std::deque<PendingEdit> batch;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_PendingEdits.empty()) return;
        batch.swap(m_PendingEdits);
    }

    const bool contextCurrent =
        m_GraphicsFactory && m_GraphicsFactory->IsPersistentContextCurrent();

    for (PendingEdit& edit : batch) {
        // 记录“本帧”编号：与 PumpOneFrame 返回的 result.frame_id 对齐。
        edit.frameId = m_FrameId.load() + 1;
        edit.contextCurrent = contextCurrent ? 1 : 0;
        try {
            ExecutePendingEdit(edit);
        } catch (const std::exception& exception) {
            edit.state = kPendingEditFailed;
            edit.diagnostic = exception.what();
        } catch (...) {
            edit.state = kPendingEditFailed;
            edit.diagnostic = "pending edit threw an unknown exception";
        }

        if (edit.state == kPendingEditExecuted) {
            ++m_PendingEditExecuted;
        } else {
            ++m_PendingEditFailed;
            // queued edit 失败不得升级为 lifecycle fault，但必须可观测。
            RecordEditFailure(edit.diagnostic);
        }
        m_PendingEditLastContextCurrent = edit.contextCurrent;
        m_PendingEditLastFrameId = edit.frameId;

        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_CompletedEdits[edit.id] = edit;
        }
    }
}

void EngineHost::AbandonPendingEdits(const char* diagnostic) noexcept {
    // HRC-3 D3：任何 teardown 都要作废 pick —— 必须放在下面的 early-return **之前**，
    // 否则"队列恰好为空"就会漏掉作废，让旧 request 在 reopen 后重新出现。
    InvalidatePickResult(diagnostic);
    std::deque<PendingEdit> batch;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_PendingEdits.empty()) return;
        batch.swap(m_PendingEdits);
    }
    const char* reason = diagnostic ? diagnostic : "runtime stopped before edit executed";
    for (PendingEdit& edit : batch) {
        edit.state = kPendingEditFailed;
        edit.diagnostic = reason;
        ++m_PendingEditFailed;
        RecordEditFailure(edit.diagnostic);
        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_CompletedEdits[edit.id] = edit;
        }
    }
}

int32_t EngineHost::PollPendingEdit(int64_t editId, RuntimeResult* result) {
    if (!result || editId <= 0) return -1;
    PendingEdit edit;
    {
        std::lock_guard<std::mutex> lock(m_Mutex);
        const auto it = m_CompletedEdits.find(editId);
        if (it == m_CompletedEdits.end()) {
            for (const PendingEdit& pending : m_PendingEdits) {
                if (pending.id == editId) return 1;
            }
            return -1;
        }
        edit = it->second;
    }

    const bool ok = edit.state == kPendingEditExecuted;
    SetResult(result,
              ok ? ENGINE_HOST_STATUS_SUCCESS : ENGINE_HOST_STATUS_SESSION_FAILED,
              ENGINE_HOST_STAGE_EDIT,
              0,
              ok ? nullptr : edit.diagnostic.c_str(),
              m_State.load());
    result->operation_id = static_cast<uint64_t>(edit.id);
    result->frame_id = edit.frameId;
    return 0;
}

int32_t EngineHost::GetPendingEditProofState(int32_t* accepted,
                                             int32_t* executed,
                                             int32_t* failed,
                                             int32_t* lastExecutedWithContextCurrent,
                                             uint64_t* lastExecutedFrameId) const {
    if (!accepted || !executed || !failed ||
        !lastExecutedWithContextCurrent || !lastExecutedFrameId) return -1;
    *accepted = m_PendingEditAccepted.load();
    *executed = m_PendingEditExecuted.load();
    *failed = m_PendingEditFailed.load();
    *lastExecutedWithContextCurrent = m_PendingEditLastContextCurrent.load();
    *lastExecutedFrameId = m_PendingEditLastFrameId.load();
    return 0;
}

int32_t EngineHost::PollEngineLogs(uint64_t afterSequence,
                                   uint8_t* outBuffer,
                                   int32_t capacity,
                                   EngineLogPollStatsV1* stats,
                                   RuntimeResult* result) {
    if (!result || !outBuffer || !stats) {
        return RecordFailure(result,
                             ENGINE_HOST_STATUS_INVALID_STATE,
                             ENGINE_HOST_STAGE_BOOTSTRAP,
                             "log poll requires result, outBuffer and stats");
    }
    if (capacity < ENGINE_HOST_LOG_POLL_BUFFER_BYTES) {
        return RecordFailure(result,
                             ENGINE_HOST_STATUS_INVALID_STATE,
                             ENGINE_HOST_STAGE_BOOTSTRAP,
                             "log poll buffer capacity must be at least "
                             "ENGINE_HOST_LOG_POLL_BUFFER_BYTES (32 * 2392)");
    }

    // Shutdown 之后停止所有后续 poll；faulted / disposed 同样拒绝。
    const int32_t state = m_State.load();
    if (m_ShutdownComplete.load() ||
        state == ENGINE_HOST_STATE_DISPOSED ||
        state == ENGINE_HOST_STATE_FAULTED) {
        return RecordFailure(result,
                             ENGINE_HOST_STATUS_INVALID_STATE,
                             ENGINE_HOST_STAGE_SHUTDOWN,
                             "engine log poll is stopped (host not running)");
    }

    // LogRing 由 Log::Init 创建，EngineHost 不创建/销毁它。
    std::shared_ptr<Engine::LogRing> ring = Engine::Log::GetLogRing();
    if (!ring) {
        return RecordFailure(result,
                             ENGINE_HOST_STATUS_INVALID_STATE,
                             ENGINE_HOST_STAGE_BOOTSTRAP,
                             "engine log ring is not initialized");
    }

    // The ring stores the v1.31 record. The V1 export copies only the frozen
    // 2392-byte prefix so old managed clients keep their exact layout.
    static_assert(sizeof(EngineLogRecordV2) == sizeof(Engine::EngineLogRecord),
                  "v1.31: engine ring record must mirror EngineLogRecordV2");
    static_assert(alignof(EngineLogRecordV2) == alignof(Engine::EngineLogRecord),
                  "v1.31: engine ring record alignment must match ABI");

    std::array<Engine::EngineLogRecord, ENGINE_HOST_LOG_POLL_BATCH> staged{};
    Engine::LogRing::PollStats ringStats;
    const size_t maxRecords = (std::min)(
        static_cast<size_t>(ENGINE_HOST_LOG_POLL_BATCH),
        static_cast<size_t>(capacity) / ENGINE_HOST_LOG_RECORD_BYTES);
    const size_t count =
        ring->Poll(afterSequence, staged.data(), maxRecords, ringStats);

    auto* records = reinterpret_cast<EngineLogRecordV1*>(outBuffer);
    for (size_t i = 0; i < count; ++i) {
        std::memcpy(&records[i], &staged[i], sizeof(EngineLogRecordV1));
    }

    std::memset(stats, 0, sizeof(*stats));
    stats->structSize = static_cast<uint32_t>(sizeof(EngineLogPollStatsV1));
    stats->recordCount = static_cast<uint32_t>(count);
    stats->nextSequence = ringStats.nextSequence;
    stats->droppedTotal = ringStats.droppedTotal;
    stats->oldestSequence = ringStats.oldestSequence;
    stats->newestSequence = ringStats.newestSequence;

    SetResult(result,
              ENGINE_HOST_STATUS_SUCCESS,
              ENGINE_HOST_STAGE_BOOTSTRAP,
              0,
              nullptr,
              m_State.load());
    return static_cast<int32_t>(count);
}

int32_t EngineHost::PollEngineLogsV2(uint64_t afterSequence,
                                     uint8_t* outBuffer,
                                     int32_t capacity,
                                     EngineLogPollStatsV1* stats,
                                     RuntimeResult* result) {
    if (!result || !outBuffer || !stats) {
        return RecordFailure(result,
                             ENGINE_HOST_STATUS_INVALID_STATE,
                             ENGINE_HOST_STAGE_BOOTSTRAP,
                             "log poll v2 requires result, outBuffer and stats");
    }
    if (capacity < ENGINE_HOST_LOG_POLL_BUFFER_V2_BYTES) {
        return RecordFailure(result,
                             ENGINE_HOST_STATUS_INVALID_STATE,
                             ENGINE_HOST_STAGE_BOOTSTRAP,
                             "log poll v2 buffer capacity must be at least "
                             "ENGINE_HOST_LOG_POLL_BUFFER_V2_BYTES (32 * 6520)");
    }

    const int32_t state = m_State.load();
    if (m_ShutdownComplete.load() ||
        state == ENGINE_HOST_STATE_DISPOSED ||
        state == ENGINE_HOST_STATE_FAULTED) {
        return RecordFailure(result,
                             ENGINE_HOST_STATUS_INVALID_STATE,
                             ENGINE_HOST_STAGE_SHUTDOWN,
                             "engine log poll is stopped (host not running)");
    }

    std::shared_ptr<Engine::LogRing> ring = Engine::Log::GetLogRing();
    if (!ring) {
        return RecordFailure(result,
                             ENGINE_HOST_STATUS_INVALID_STATE,
                             ENGINE_HOST_STAGE_BOOTSTRAP,
                             "engine log ring is not initialized");
    }

    static_assert(sizeof(EngineLogRecordV2) == sizeof(Engine::EngineLogRecord),
                  "v1.31: engine ring record must mirror EngineLogRecordV2");
    static_assert(alignof(EngineLogRecordV2) == alignof(Engine::EngineLogRecord),
                  "v1.31: engine ring record alignment must match ABI");

    auto* records = reinterpret_cast<Engine::EngineLogRecord*>(outBuffer);
    const size_t maxRecords = (std::min)(
        static_cast<size_t>(ENGINE_HOST_LOG_POLL_BATCH),
        static_cast<size_t>(capacity) / ENGINE_HOST_LOG_RECORD_V2_BYTES);
    Engine::LogRing::PollStats ringStats;
    const size_t count =
        ring->Poll(afterSequence, records, maxRecords, ringStats);

    std::memset(stats, 0, sizeof(*stats));
    stats->structSize = static_cast<uint32_t>(sizeof(EngineLogPollStatsV1));
    stats->recordCount = static_cast<uint32_t>(count);
    stats->nextSequence = ringStats.nextSequence;
    stats->droppedTotal = ringStats.droppedTotal;
    stats->oldestSequence = ringStats.oldestSequence;
    stats->newestSequence = ringStats.newestSequence;

    SetResult(result,
              ENGINE_HOST_STATUS_SUCCESS,
              ENGINE_HOST_STAGE_BOOTSTRAP,
              0,
              nullptr,
              m_State.load());
    return static_cast<int32_t>(count);
}

}

#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>

namespace editor_bridge {

enum class ViewportRequestKind : uint8_t {
    CameraState = 0,
    Resize,
    Pick,
    SurfaceRecreate,
    SceneSwitch,
    ViewportDestroy
};

enum class ViewportLifecycleState : uint8_t {
    Active = 0,
    Closing,
    Destroyed
};

enum class ViewportCompletionStatus : uint8_t {
    Completed = 0,
    Failed,
    Cancelled,
    Stale,
    Rejected
};

struct ViewportRequestEnvelope {
    uint64_t request_sequence = 0;
    uint64_t viewport_id = 0;
    uint64_t surface_generation = 0;
    uint64_t scene_generation = 0;
    ViewportRequestKind kind = ViewportRequestKind::CameraState;
};

struct ViewportResultEnvelope {
    uint64_t request_sequence = 0;
    uint64_t viewport_id = 0;
    uint64_t surface_generation = 0;
    uint64_t scene_generation = 0;
    ViewportCompletionStatus status = ViewportCompletionStatus::Rejected;
};

class ViewportRuntimeCoordinator {
public:
    ViewportLifecycleState Lifecycle() const {
        std::lock_guard<std::mutex> lock(m_Mutex);
        return m_Lifecycle;
    }

    bool BeginClosing() {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_Lifecycle != ViewportLifecycleState::Active) return false;
        m_Lifecycle = ViewportLifecycleState::Closing;
        for (auto& request : m_Open) {
            if (request.request_sequence != 0) {
                m_Last = ViewportResultEnvelope{request.request_sequence,
                    request.viewport_id, request.surface_generation,
                    request.scene_generation, ViewportCompletionStatus::Cancelled};
                request.request_sequence = 0;
            }
        }
        return true;
    }

    bool MarkDestroyed() {
        std::lock_guard<std::mutex> lock(m_Mutex);
        if (m_Lifecycle != ViewportLifecycleState::Closing) return false;
        m_Lifecycle = ViewportLifecycleState::Destroyed;
        return true;
    }

    bool CanAcceptRequests() const {
        std::lock_guard<std::mutex> lock(m_Mutex);
        return m_Lifecycle == ViewportLifecycleState::Active;
    }

    uint64_t BeginRequest(uint64_t viewportId, ViewportRequestKind kind,
                          uint64_t surfaceGeneration, uint64_t sceneGeneration) {
        const uint64_t sequence = m_NextSequence.fetch_add(1) + 1;
        m_Open[static_cast<size_t>(kind)] = ViewportRequestEnvelope{
            sequence, viewportId, surfaceGeneration, sceneGeneration, kind};
        return sequence;
    }

    std::optional<ViewportRequestEnvelope> FindOpen(ViewportRequestKind kind) const {
        std::lock_guard<std::mutex> lock(m_Mutex);
        const auto& value = m_Open[static_cast<size_t>(kind)];
        return value.request_sequence == 0 ? std::nullopt : std::optional(value);
    }

    ViewportResultEnvelope Complete(uint64_t sequence, uint64_t viewportId,
                                    uint64_t surfaceGeneration,
                                    uint64_t sceneGeneration,
                                    ViewportCompletionStatus status) {
        std::lock_guard<std::mutex> lock(m_Mutex);
        for (auto& request : m_Open)
            if (request.request_sequence == sequence) request.request_sequence = 0;
        m_Last = ViewportResultEnvelope{sequence, viewportId, surfaceGeneration,
                                        sceneGeneration, status};
        return m_Last;
    }

    bool IsResultCurrent(const ViewportResultEnvelope& result,
                         uint64_t viewportId,
                         uint64_t surfaceGeneration,
                         uint64_t sceneGeneration) const {
        std::lock_guard<std::mutex> lock(m_Mutex);
        return result.viewport_id == viewportId &&
               result.surface_generation == surfaceGeneration &&
               result.scene_generation == sceneGeneration;
    }

    void AdvanceSurfaceGeneration() { std::lock_guard<std::mutex> lock(m_Mutex); ++m_SurfaceGeneration; }
    void AdvanceSceneGeneration() { std::lock_guard<std::mutex> lock(m_Mutex); ++m_SceneGeneration; }
    uint64_t SurfaceGeneration() const { std::lock_guard<std::mutex> lock(m_Mutex); return m_SurfaceGeneration; }
    uint64_t SceneGeneration() const { std::lock_guard<std::mutex> lock(m_Mutex); return m_SceneGeneration; }
    ViewportResultEnvelope LastResult() const { std::lock_guard<std::mutex> lock(m_Mutex); return m_Last; }

private:
    static constexpr size_t kKinds = 6;
    mutable std::mutex m_Mutex;
    std::atomic<uint64_t> m_NextSequence{0};
    ViewportLifecycleState m_Lifecycle = ViewportLifecycleState::Active;
    uint64_t m_SurfaceGeneration = 0;
    uint64_t m_SceneGeneration = 0;
    ViewportRequestEnvelope m_Open[kKinds]{};
    ViewportResultEnvelope m_Last{};
};

} // namespace editor_bridge
#pragma once

/**
 * @file AgentPieControl.h
 * @brief Authoritative PIE state machine and deterministic input injection (9.452).
 *
 * Mirrors the native EditorSceneManager PIE contract at the agent-core level:
 *   Stopped --Play--> Playing --Pause--> Paused --Step--> Paused(step pending)
 *   Playing/Paused --Stop--> Stopped
 *
 * Session integration additionally snapshots the editable agent state on Play
 * and restores it on Stop (runtime mutations are discarded, PIE isolation).
 * Input events (keyboard/mouse/gamepad down/up/axis) are queued FIFO with a
 * fixed capacity and consumed one per actually stepped PIE frame.
 */

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>

namespace engine_agent {

enum class AgentPieState : int32_t {
    Stopped = 0,
    Playing = 1,
    Paused = 2
};

enum class AgentInputDevice : uint8_t {
    Keyboard = 0,
    Mouse = 1,
    Gamepad = 2
};

enum class AgentInputAction : uint8_t {
    Down = 0,
    Up = 1,
    Axis = 2
};

struct AgentInputEvent {
    int32_t code = 0;
    float value = 0.0f;
    AgentInputDevice device = AgentInputDevice::Keyboard;
    AgentInputAction action = AgentInputAction::Down;
};

inline constexpr size_t kAgentPieInputQueueCapacity = 4096;

inline bool ValidateAgentInputEvent(const AgentInputEvent& event) {
    if (static_cast<uint8_t>(event.device) >
        static_cast<uint8_t>(AgentInputDevice::Gamepad)) {
        return false;
    }
    if (static_cast<uint8_t>(event.action) >
        static_cast<uint8_t>(AgentInputAction::Axis)) {
        return false;
    }
    if (event.code < 0) return false;
    if (!std::isfinite(event.value)) return false;
    return true;
}

class AgentPieController {
public:
    AgentPieState State() const { return m_State; }
    bool IsStopped() const { return m_State == AgentPieState::Stopped; }
    bool IsPlaying() const { return m_State == AgentPieState::Playing; }
    bool IsPaused() const { return m_State == AgentPieState::Paused; }
    bool IsStepRequested() const { return m_StepRequested; }
    uint64_t FrameIndex() const { return m_FrameIndex; }
    uint64_t PlayCount() const { return m_PlayCount; }
    uint64_t StopCount() const { return m_StopCount; }
    size_t PendingInputCount() const { return m_InputQueue.size(); }
    uint64_t ConsumedInputCount() const { return m_ConsumedInputs; }

    bool Play() {
        if (m_State != AgentPieState::Stopped) return false;
        m_State = AgentPieState::Playing;
        m_FrameIndex = 0;
        m_StepRequested = false;
        ++m_PlayCount;
        return true;
    }

    /** Toggles Playing <-> Paused; rejects when stopped. */
    bool TogglePause() {
        if (m_State == AgentPieState::Playing) {
            m_State = AgentPieState::Paused;
            return true;
        }
        if (m_State == AgentPieState::Paused) {
            m_State = AgentPieState::Playing;
            m_StepRequested = false;
            return true;
        }
        return false;
    }

    bool RequestStep() {
        if (m_State != AgentPieState::Paused) return false;
        m_StepRequested = true;
        return true;
    }

    bool Stop() {
        if (m_State == AgentPieState::Stopped) return false;
        m_State = AgentPieState::Stopped;
        m_StepRequested = false;
        m_FrameIndex = 0;
        m_InputQueue.clear();
        ++m_StopCount;
        return true;
    }

    bool EnqueueInput(const AgentInputEvent& event) {
        if (!ValidateAgentInputEvent(event)) return false;
        if (m_InputQueue.size() >= kAgentPieInputQueueCapacity) return false;
        m_InputQueue.push_back(event);
        return true;
    }

    /**
     * Advances one PIE frame when Playing, or a single requested step when
     * Paused. Consumes at most one queued input event for that frame.
     */
    bool AdvanceFrame() {
        const bool playing = m_State == AgentPieState::Playing;
        const bool stepping =
            m_State == AgentPieState::Paused && m_StepRequested;
        if (!playing && !stepping) return false;
        ++m_FrameIndex;
        if (stepping) m_StepRequested = false;
        if (!m_InputQueue.empty()) {
            m_InputQueue.pop_front();
            ++m_ConsumedInputs;
        }
        return true;
    }

    bool AdvanceFrames(uint32_t frames) {
        if (frames == 0) return false;
        for (uint32_t i = 0; i < frames; ++i) {
            if (!AdvanceFrame()) return false;
        }
        return true;
    }

private:
    AgentPieState m_State = AgentPieState::Stopped;
    bool m_StepRequested = false;
    uint64_t m_FrameIndex = 0;
    uint64_t m_PlayCount = 0;
    uint64_t m_StopCount = 0;
    uint64_t m_ConsumedInputs = 0;
    std::deque<AgentInputEvent> m_InputQueue;
};

}  // namespace engine_agent

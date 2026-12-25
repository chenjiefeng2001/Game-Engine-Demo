#pragma once

/**
 * @file AnimationTimelinePanel.h
 * @brief Dockable animation timeline editor panel (9.426).
 */

#include "Engine/Types.h"
#include "Engine/Core/Renderer/Mesh.h"
#include "Engine/Editor/Animation/EditorAnimationTimelineState.h"
#include "Engine/Editor/Animation/EditorAnimationTangents.h"

#include <imgui.h>
#include <array>
#include <functional>
#include <string>

namespace Engine {
namespace Animation {

    class AnimationTimelinePanel {
    public:
        AnimationTimelinePanel();
        ~AnimationTimelinePanel() = default;
        AnimationTimelinePanel(const AnimationTimelinePanel&) = delete;
        AnimationTimelinePanel& operator=(const AnimationTimelinePanel&) = delete;

        void OnImGui();
        void SetVisible(bool visible) { m_Visible = visible; }
        bool IsVisible() const { return m_Visible; }

        bool SyncTarget(const std::shared_ptr<Mesh>& mesh,
                        const std::string& name);

        EditorAnimationTimelineState& State() { return m_State; }
        const EditorAnimationTimelineState& State() const { return m_State; }

        /// Playback transport (mainstream timeline play/pause preview):
        /// m_Playhead advances by real time in OnImGui while playing, honoring
        /// the timeline duration and loop mode (Once stops at duration, Loop
        /// wraps, PingPong reflects). Toggle/Advance/SetPlayhead are pure and
        /// headless-testable; invalid input rejects without mutating state.
        float Playhead() const { return m_Playhead; }
        bool SetPlayhead(float32 time);
        /// Maps a timeline bar local X coordinate in [0, width] to playhead
        /// time `duration * clamp(localX, 0, width) / width` (click/drag
        /// scrubbing). Rejects non-finite inputs, width <= 0 and non-positive
        /// duration; leaves the playhead untouched on failure.
        bool SetPlayheadFromTimelineBar(float32 localX, float32 width);
        bool IsPlaying() const { return m_Playing; }
        bool TogglePlayback();
        bool AdvancePlayback(float32 deltaSeconds);

        /// Timeline navigation: jumps the playhead to the nearest active
        /// keyframe/marker strictly before or after the current playhead.
        /// Returns false and leaves the playhead untouched when none exists.
        bool JumpToPreviousKeyframe();
        bool JumpToNextKeyframe();
        bool JumpToPreviousMarker();
        bool JumpToNextMarker();

        /// Optional playback event callback (mainstream timeline notifies):
        /// invoked for each timeline event crossed while AdvancePlayback
        /// traverses forward/backward motion, including Loop wraps and
        /// PingPong reflections, in deterministic chronological order.
        using AnimationEventCallback =
            std::function<void(const EditorAnimationEvent&)>;
        void SetAnimationEventCallback(AnimationEventCallback cb) {
            m_EventCallback = std::move(cb);
        }

        /// Playback sub-range (mainstream loop-region preview): when enabled,
        /// TogglePlayback/AdvancePlayback operate inside [start, end] and honor
        /// Once/Loop/PingPong within that range. SetPlaybackRange requires
        /// finite bounds with 0 <= start < end <= timeline duration (> 0) and
        /// leaves the previous range untouched on failure.
        bool SetPlaybackRange(float32 start, float32 end);
        void ClearPlaybackRange();
        bool HasPlaybackRange() const { return m_PlaybackRangeEnabled; }
        float32 PlaybackRangeStart() const { return m_PlaybackRangeStart; }
        float32 PlaybackRangeEnd() const { return m_PlaybackRangeEnd; }
        /// Enables playback over the currently selected timeline range
        /// (selection.rangeId); rejects when nothing is selected or the range
        /// bounds are not valid for playback.
        bool UseSelectedRangeForPlayback();

        /// Renames the selected track to @p name. Rejects when no track is
        /// selected, the track is missing, the name is empty or unchanged.
        bool RenameSelectedTrack(const std::string& name);
        /// Sets the selected track's interpolation mode (Step/Linear/Smooth).
        /// Rejects when no track is selected or the mode is unchanged.
        bool SetSelectedTrackInterpolation(AnimationInterpolation mode);
        /// Adds a named range [start, end] to the timeline. Rejects empty
        /// names, non-finite values and start > end.
        bool AddRangeFromInputs(const std::string& name, float start, float end);
        /// Moves the selected keyframe to @p newTime via the timeline state.
        /// Rejects when no keyframe is selected or the move fails.
        bool MoveSelectedKeyframe(float32 newTime);
        /// Sets the selected keyframe's value components via the timeline
        /// state. Rejects when no keyframe is selected or any used component
        /// is non-finite.
        bool SetSelectedKeyframeValue(const std::array<float32, 4>& value);
        /// Recalculates the timeline duration from its content (keyframes,
        /// markers, events, ranges). Returns true only when the duration
        /// actually changed; a no-op leaves undo history untouched.
        bool RecalculateTimelineDuration();
        /// Event / range editing around the timeline selection. Reject when
        /// nothing is selected or the state command rejects.
        bool MoveSelectedEvent(float32 newTime);
        bool RenameSelectedEvent(const std::string& name);
        bool SetSelectedEventPayload(const std::string& payload);
        bool RenameSelectedRange(const std::string& name);
        /// Sets the timeline frame rate (finite and > 0; unchanged values
        /// reject) and loop mode (Once/Loop/PingPong; unchanged reject).
        /// Both go through the timeline state undo history.
        bool SetFrameRate(float32 frameRate);
        bool SetLoopMode(AnimationLoopMode mode);
        /// Adds a keyframe {value, 0, 0, 1} at @p time on the selected track,
        /// or on the first track when no track is selected. Rejects empty
        /// timelines, non-finite times and locked/invalid results.
        bool AddKeyToSelectedTrack(float32 time, float32 value);
        /// Samples the selected track at @p time (time is wrapped by the
        /// timeline duration and loop mode when duration > 0) and writes the
        /// evaluated value into @p outValues. Rejects when no track is
        /// selected, it has no keyframes, the time is non-finite or sampling
        /// fails; @p outValues is untouched on failure.
        bool SampleSelectedTrackAt(float32 time,
                                   std::array<float32, 4>& outValues) const;
        /// Samples the selected track at the panel's current playhead.
        bool SampleSelectedTrackAtPlayhead(
            std::array<float32, 4>& outValues) const;

    private:
        void DrawToolbar();
        void DrawTrackList();
        void DrawTimeline();
        void SetStatus(bool ok, const char* okText, const char* failText);
        void EmitPlaybackEvents(float32 startPlayhead, float32 deltaSeconds,
                                float32 rangeStart, float32 rangeEnd,
                                AnimationLoopMode mode,
                                float32 initialDirection);
        void EmitPlaybackBoundaryEvents(float32 time);

        bool m_Visible = false;
        EditorAnimationTimelineState m_State;
        std::shared_ptr<Mesh> m_SelectedMesh;
        std::string m_SelectedName;
        char m_FilePath[260] = "animation_timeline.json";
        char m_TrackName[64] = "Track";
        char m_MarkerName[64] = "Marker";
        char m_RangeName[64] = "Range";
        float m_Playhead = 0.0f;
        bool m_Playing = false;
        float m_PlaybackDirection = 1.0f;
        bool m_PlaybackRangeEnabled = false;
        float m_PlaybackRangeStart = 0.0f;
        float m_PlaybackRangeEnd = 0.0f;
        float m_NewKeyTime = 0.0f;
        float m_NewKeyValue = 0.0f;
        float m_KeyMoveTime = 0.0f;
        float m_KeyValue[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        float m_FrameRateInput = 30.0f;
        float m_TrimStart = 0.0f;
        float m_TrimEnd = 1.0f;
        float m_RangeStart = 0.0f;
        float m_RangeEnd = 1.0f;
        float m_RetimeScale = 1.0f;
        float m_RetimeOffset = 0.0f;
        float m_QuantizeStep = 0.1f;
        float m_ReduceTolerance = 0.01f;
        float m_InTangent[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        float m_OutTangent[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        char m_EventName[64] = "Event";
        char m_EventPayload[128] = "";
        bool m_StatusOk = true;
        std::string m_Status = "Animation timeline ready.";
        AnimationEventCallback m_EventCallback;
    };

} // namespace Animation
} // namespace Engine

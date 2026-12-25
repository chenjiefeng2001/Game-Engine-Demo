#include "Engine/Editor/Animation/AnimationTimelinePanel.h"
#include "Engine/Editor/Animation/EditorAnimationMarkers.h"
#include "Engine/Editor/Animation/EditorAnimationTimelineSerialization.h"
#include "Engine/Editor/Animation/EditorAnimationSampling.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace Engine {
namespace Animation {

    AnimationTimelinePanel::AnimationTimelinePanel() {
        m_State.AddTrack("Position", Engine::AnimationPropertyType::Vec3);
    }

    void AnimationTimelinePanel::SetStatus(bool ok, const char* okText,
                                          const char* failText) {
        m_StatusOk = ok;
        const char* text = ok ? okText : failText;
        m_Status = (text && text[0]) ? text : (ok ? "Done." : "Operation failed.");
    }

    bool AnimationTimelinePanel::SyncTarget(const std::shared_ptr<Mesh>& mesh,
                                            const std::string& name) {
        const bool changed = (m_SelectedMesh.get() != mesh.get()) ||
                             (m_SelectedName != name);
        m_SelectedMesh = mesh;
        m_SelectedName = name;
        if (changed) {
            if (mesh && mesh->IsValid())
                SetStatus(true, "Selected mesh bound for animation authoring.", "");
            else
                SetStatus(true, "No mesh selected.", "");
        }
        return true;
    }

    bool AnimationTimelinePanel::RenameSelectedTrack(const std::string& name) {
        const uint32 trackId = m_State.GetSelection().trackId;
        if (trackId == 0u) return false;
        const EditorAnimationTrack* track =
            FindEditorAnimationTrack(m_State.Timeline(), trackId);
        if (!track || track->name == name) return false;
        return m_State.RenameTrack(trackId, name);
    }

    bool AnimationTimelinePanel::SetSelectedTrackInterpolation(
        AnimationInterpolation mode) {
        const uint32 trackId = m_State.GetSelection().trackId;
        if (trackId == 0u) return false;
        const EditorAnimationTrack* track =
            FindEditorAnimationTrack(m_State.Timeline(), trackId);
        if (!track || track->interpolation == mode) return false;
        return m_State.SetTrackInterpolation(trackId, mode);
    }

    bool AnimationTimelinePanel::AddRangeFromInputs(const std::string& name,
                                                    float start, float end) {
        return m_State.AddRange(start, end, name) != 0u;
    }

    bool AnimationTimelinePanel::MoveSelectedKeyframe(float32 newTime) {
        const uint32 trackId = m_State.GetSelection().trackId;
        const uint32 keyframeId = m_State.GetSelection().keyframeId;
        if (trackId == 0u || keyframeId == 0u) return false;
        return m_State.MoveKeyframe(trackId, keyframeId, newTime);
    }

    bool AnimationTimelinePanel::SetSelectedKeyframeValue(
        const std::array<float32, 4>& value) {
        const uint32 trackId = m_State.GetSelection().trackId;
        const uint32 keyframeId = m_State.GetSelection().keyframeId;
        if (trackId == 0u || keyframeId == 0u) return false;
        return m_State.SetKeyframeValue(trackId, keyframeId, value);
    }

    bool AnimationTimelinePanel::RecalculateTimelineDuration() {
        const float32 before = m_State.Timeline().duration;
        const float32 after = m_State.RecalculateDuration();
        return after != before;
    }

    bool AnimationTimelinePanel::MoveSelectedEvent(float32 newTime) {
        const uint32 eventId = m_State.GetSelection().eventId;
        if (eventId == 0u) return false;
        return m_State.MoveEvent(eventId, newTime);
    }

    bool AnimationTimelinePanel::RenameSelectedEvent(const std::string& name) {
        const uint32 eventId = m_State.GetSelection().eventId;
        if (eventId == 0u) return false;
        return m_State.SetEventName(eventId, name);
    }

    bool AnimationTimelinePanel::SetSelectedEventPayload(
        const std::string& payload) {
        const uint32 eventId = m_State.GetSelection().eventId;
        if (eventId == 0u) return false;
        return m_State.SetEventPayload(eventId, payload);
    }

    bool AnimationTimelinePanel::RenameSelectedRange(const std::string& name) {
        const uint32 rangeId = m_State.GetSelection().rangeId;
        if (rangeId == 0u) return false;
        return m_State.SetRangeName(rangeId, name);
    }

    bool AnimationTimelinePanel::SetFrameRate(float32 frameRate) {
        return m_State.SetFrameRate(frameRate);
    }

    bool AnimationTimelinePanel::SetLoopMode(AnimationLoopMode mode) {
        return m_State.SetLoopMode(mode);
    }

    bool AnimationTimelinePanel::AddKeyToSelectedTrack(float32 time,
                                                       float32 value) {
        if (m_State.Timeline().tracks.empty()) return false;
        uint32 trackId = m_State.GetSelection().trackId;
        if (trackId == 0u) trackId = m_State.Timeline().tracks.front().id;
        std::array<float32, 4> values{value, 0.0f, 0.0f, 1.0f};
        return m_State.AddKeyframe(trackId, time, values) != 0u;
    }

    bool AnimationTimelinePanel::SampleSelectedTrackAt(
        float32 time, std::array<float32, 4>& outValues) const {
        const uint32 trackId = m_State.GetSelection().trackId;
        if (trackId == 0u || !std::isfinite(time)) return false;
        const EditorAnimationTrack* track =
            FindEditorAnimationTrack(m_State.Timeline(), trackId);
        if (!track || track->keyframes.empty()) return false;
        float32 sampleTime = time;
        const float32 duration = m_State.Timeline().duration;
        if (duration > 0.0f)
            sampleTime = WrapEditorAnimationTime(
                time, duration, m_State.Timeline().loopMode);
        std::array<float32, 4> values{};
        if (!SampleEditorAnimationTrack(*track, sampleTime, values))
            return false;
        outValues = values;
        return true;
    }

    bool AnimationTimelinePanel::SampleSelectedTrackAtPlayhead(
        std::array<float32, 4>& outValues) const {
        return SampleSelectedTrackAt(m_Playhead, outValues);
    }

    namespace {
        bool IsUsablePlaybackRange(const EditorAnimationTimeline& timeline,
                                   float32 start, float32 end) {
            return std::isfinite(timeline.duration) && timeline.duration > 0.0f &&
                   std::isfinite(start) && std::isfinite(end) &&
                   start >= 0.0f && end > start && end <= timeline.duration;
        }
    }

    bool AnimationTimelinePanel::SetPlayhead(float32 time) {
        if (!std::isfinite(time) || time < 0.0f) return false;
        m_Playhead = time;
        const EditorAnimationTimeline& timeline = m_State.Timeline();
        if (m_Playing && timeline.loopMode == AnimationLoopMode::Once &&
            timeline.duration > 0.0f) {
            const float32 end = m_PlaybackRangeEnabled
                                    ? m_PlaybackRangeEnd
                                    : timeline.duration;
            if (m_Playhead >= end) m_Playing = false;
        }
        return true;
    }

    bool AnimationTimelinePanel::SetPlayheadFromTimelineBar(float32 localX,
                                                           float32 width) {
        if (!std::isfinite(localX) || !std::isfinite(width) || width <= 0.0f)
            return false;
        const float32 duration = m_State.Timeline().duration;
        if (!std::isfinite(duration) || duration <= 0.0f) return false;
        const float32 clamped = std::clamp(localX, 0.0f, width);
        const float32 time = duration * (clamped / width);
        if (!std::isfinite(time) || time < 0.0f) return false;
        m_Playhead = time;
        if (m_Playing && m_State.Timeline().loopMode == AnimationLoopMode::Once) {
            const float32 end = m_PlaybackRangeEnabled
                                    ? m_PlaybackRangeEnd
                                    : duration;
            if (m_Playhead >= end) m_Playing = false;
        }
        return true;
    }

    bool AnimationTimelinePanel::SetPlaybackRange(float32 start, float32 end) {
        const EditorAnimationTimeline& timeline = m_State.Timeline();
        if (!IsUsablePlaybackRange(timeline, start, end)) return false;
        m_PlaybackRangeStart = start;
        m_PlaybackRangeEnd = end;
        m_PlaybackRangeEnabled = true;
        return true;
    }

    void AnimationTimelinePanel::ClearPlaybackRange() {
        m_PlaybackRangeEnabled = false;
        m_PlaybackRangeStart = 0.0f;
        m_PlaybackRangeEnd = 0.0f;
    }

    bool AnimationTimelinePanel::UseSelectedRangeForPlayback() {
        const uint32 rangeId = m_State.GetSelection().rangeId;
        if (rangeId == 0u) return false;
        for (const EditorAnimationRange& range : m_State.Timeline().ranges) {
            if (range.id != rangeId) continue;
            return SetPlaybackRange(range.startTime, range.endTime);
        }
        return false;
    }

    bool AnimationTimelinePanel::TogglePlayback() {
        if (m_Playing) {
            m_Playing = false;
            return true;
        }
        const EditorAnimationTimeline& timeline = m_State.Timeline();
        if (!std::isfinite(timeline.duration) || timeline.duration <= 0.0f)
            return false;
        if (m_PlaybackRangeEnabled) {
            if (!IsUsablePlaybackRange(timeline, m_PlaybackRangeStart,
                                       m_PlaybackRangeEnd))
                return false;
            if (m_Playhead < m_PlaybackRangeStart ||
                m_Playhead >= m_PlaybackRangeEnd) {
                m_Playhead = m_PlaybackRangeStart;
                m_PlaybackDirection = 1.0f;
            } else if (!std::isfinite(m_PlaybackDirection) ||
                       m_PlaybackDirection == 0.0f) {
                m_PlaybackDirection = 1.0f;
            }
            m_Playing = true;
            return true;
        }
        if (timeline.loopMode == AnimationLoopMode::Once &&
            m_Playhead >= timeline.duration) {
            m_Playhead = 0.0f;
            m_PlaybackDirection = 1.0f;
        } else if (!std::isfinite(m_PlaybackDirection) ||
                   m_PlaybackDirection == 0.0f) {
            m_PlaybackDirection = 1.0f;
        }
        m_Playing = true;
        return true;
    }

    void AnimationTimelinePanel::EmitPlaybackBoundaryEvents(float32 time) {
        if (!m_EventCallback) return;
        std::vector<EditorAnimationEvent> events =
            EventsAtTime(m_State.Timeline().events, time, 1e-5f);
        std::sort(events.begin(), events.end(),
                  [](const EditorAnimationEvent& a,
                     const EditorAnimationEvent& b) {
                      if (a.time != b.time) return a.time < b.time;
                      return a.id < b.id;
                  });
        for (const EditorAnimationEvent& event : events)
            m_EventCallback(event);
    }

    void AnimationTimelinePanel::EmitPlaybackEvents(
        float32 startPlayhead, float32 deltaSeconds, float32 rangeStart,
        float32 rangeEnd, AnimationLoopMode mode, float32 initialDirection) {
        if (!m_EventCallback || !std::isfinite(deltaSeconds) ||
            deltaSeconds <= 0.0f || !std::isfinite(startPlayhead) ||
            !std::isfinite(rangeStart) || !std::isfinite(rangeEnd) ||
            rangeEnd <= rangeStart)
            return;
        const auto& events = m_State.Timeline().events;
        if (events.empty()) return;
        const auto emitInterval = [&](float32 fromTime, float32 toTime) {
            if (fromTime == toTime) return;
            std::vector<EditorAnimationEvent> crossed;
            if (!CollectEditorAnimationEventsCrossed(events, fromTime,
                                                      toTime, crossed))
                return;
            for (const EditorAnimationEvent& event : crossed)
                m_EventCallback(event);
        };
        float32 pos = startPlayhead;
        float32 remaining = deltaSeconds;
        if (mode == AnimationLoopMode::Once) {
            if (pos < rangeStart) pos = rangeStart;
            const float32 next = (std::min)(rangeEnd, pos + remaining);
            if (next > pos) emitInterval(pos, next);
            return;
        }
        const float32 span = rangeEnd - rangeStart;
        if (!std::isfinite(span) || span <= 0.0f) return;
        if (mode == AnimationLoopMode::Loop) {
            if (pos < rangeStart || pos >= rangeEnd) {
                float32 relative = std::fmod(pos - rangeStart, span);
                if (relative < 0.0f) relative += span;
                pos = rangeStart + relative;
            }
            int guard = 0;
            while (remaining > 1e-7f && guard++ < 100000) {
                const float32 step = (std::min)(remaining, rangeEnd - pos);
                if (step > 0.0f) {
                    emitInterval(pos, pos + step);
                    pos += step;
                    remaining -= step;
                }
                if (pos >= rangeEnd - 1e-7f &&
                    (remaining > 1e-7f || step > 0.0f)) {
                    pos = rangeStart;
                    EmitPlaybackBoundaryEvents(rangeStart);
                }
            }
            return;
        }
        // PingPong: walk the buffered path, reflecting at both bounds.
        if (pos < rangeStart)
            pos = rangeStart;
        else if (pos > rangeEnd)
            pos = rangeEnd;
        float32 direction = initialDirection >= 0.0f ? 1.0f : -1.0f;
        if (direction > 0.0f && pos >= rangeEnd - 1e-7f)
            direction = -1.0f;
        else if (direction < 0.0f && pos <= rangeStart + 1e-7f)
            direction = 1.0f;
        int guard = 0;
        while (remaining > 1e-7f && guard++ < 100000) {
            const float32 target = direction > 0.0f ? rangeEnd : rangeStart;
            const float32 distance = std::fabs(target - pos);
            if (distance <= 1e-7f) {
                direction = -direction;
                continue;
            }
            const float32 step = (std::min)(remaining, distance);
            const float32 next = pos + direction * step;
            emitInterval(pos, next);
            pos = next;
            remaining -= step;
            if (remaining > 1e-7f && pos >= rangeEnd - 1e-7f)
                direction = -1.0f;
            else if (remaining > 1e-7f && pos <= rangeStart + 1e-7f)
                direction = 1.0f;
        }
    }

    bool AnimationTimelinePanel::AdvancePlayback(float32 deltaSeconds) {
        if (!m_Playing) return false;
        const EditorAnimationTimeline& timeline = m_State.Timeline();
        if (!std::isfinite(timeline.duration) || timeline.duration <= 0.0f) {
            m_Playing = false;
            return false;
        }
        if (m_PlaybackRangeEnabled) {
            if (!IsUsablePlaybackRange(timeline, m_PlaybackRangeStart,
                                       m_PlaybackRangeEnd))
                return false;
            const float32 oldPlayhead = m_Playhead;
            const float32 oldDirection = m_PlaybackDirection;
            float32 startPlayhead = m_Playhead;
            if (startPlayhead < m_PlaybackRangeStart)
                startPlayhead = m_PlaybackRangeStart;
            else if (startPlayhead > m_PlaybackRangeEnd)
                startPlayhead = m_PlaybackRangeEnd;
            float32 nextPlayhead = startPlayhead;
            float32 nextDirection = m_PlaybackDirection;
            bool reachedEnd = false;
            if (!AdvanceEditorAnimationPlayheadInRange(
                    nextPlayhead, nextDirection, deltaSeconds,
                    m_PlaybackRangeStart, m_PlaybackRangeEnd,
                    timeline.loopMode, reachedEnd))
                return false;
            m_Playhead = nextPlayhead;
            m_PlaybackDirection = nextDirection;
            if (reachedEnd) m_Playing = false;
            EmitPlaybackEvents(startPlayhead, deltaSeconds,
                               m_PlaybackRangeStart, m_PlaybackRangeEnd,
                               timeline.loopMode, oldDirection);
            return m_Playhead != oldPlayhead ||
                   m_PlaybackDirection != oldDirection || reachedEnd;
        }
        bool reachedEnd = false;
        const float32 oldPlayhead = m_Playhead;
        const float32 oldDirection = m_PlaybackDirection;
        if (!AdvanceEditorAnimationPlayhead(
                m_Playhead, m_PlaybackDirection, deltaSeconds,
                timeline.duration, timeline.loopMode, reachedEnd))
            return false;
        if (reachedEnd) m_Playing = false;
        EmitPlaybackEvents(oldPlayhead, deltaSeconds, 0.0f, timeline.duration,
                           timeline.loopMode, oldDirection);
        return m_Playhead != oldPlayhead ||
               m_PlaybackDirection != oldDirection || reachedEnd;
    }

    bool AnimationTimelinePanel::JumpToPreviousKeyframe() {
        float32 target = 0.0f;
        if (!FindPreviousEditorAnimationKeyframeTime(
                m_State.Timeline(), m_Playhead, target))
            return false;
        return SetPlayhead(target);
    }

    bool AnimationTimelinePanel::JumpToNextKeyframe() {
        float32 target = 0.0f;
        if (!FindNextEditorAnimationKeyframeTime(
                m_State.Timeline(), m_Playhead, target))
            return false;
        return SetPlayhead(target);
    }

    bool AnimationTimelinePanel::JumpToPreviousMarker() {
        float32 target = 0.0f;
        if (!FindPreviousEditorAnimationMarkerTime(
                m_State.Timeline(), m_Playhead, target))
            return false;
        return SetPlayhead(target);
    }

    bool AnimationTimelinePanel::JumpToNextMarker() {
        float32 target = 0.0f;
        if (!FindNextEditorAnimationMarkerTime(
                m_State.Timeline(), m_Playhead, target))
            return false;
        return SetPlayhead(target);
    }

    void AnimationTimelinePanel::DrawToolbar() {
        if (ImGui::Button("New")) {
            EditorAnimationTimeline timeline;
            timeline.name = "Timeline";
            if (m_State.SetTimeline(timeline)) {
                m_State.AddTrack("Position", Engine::AnimationPropertyType::Vec3);
                SetStatus(true, "New timeline.", "");
            } else {
                SetStatus(false, "", "New timeline failed.");
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Save")) {
            if (SaveEditorAnimationTimelineToFile(m_State.Timeline(), m_FilePath))
                SetStatus(true, "Timeline saved.", "");
            else
                SetStatus(false, "", "Save failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Load")) {
            EditorAnimationTimeline loaded;
            if (LoadEditorAnimationTimelineFromFile(m_FilePath, loaded) &&
                m_State.SetTimeline(loaded)) {
                SetStatus(true, "Timeline loaded.", "");
            } else {
                SetStatus(false, "", "Load failed.");
            }
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(180.0f);
        ImGui::InputText("##TimelineFile", m_FilePath, sizeof(m_FilePath));
        ImGui::SameLine();
        ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
        ImGui::SameLine();
        ImGui::BeginDisabled(!m_State.CanUndo());
        if (ImGui::Button("Undo")) {
            if (m_State.Undo()) SetStatus(true, "Undo applied.", "");
            else SetStatus(false, "", "Undo failed.");
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!m_State.CanRedo());
        if (ImGui::Button("Redo")) {
            if (m_State.Redo()) SetStatus(true, "Redo applied.", "");
            else SetStatus(false, "", "Redo failed.");
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::SetNextItemWidth(80.0f);
        ImGui::InputFloat("Playhead", &m_Playhead, 0.05f, 0.0f, "%.2f");
        if (!std::isfinite(m_Playhead) || m_Playhead < 0.0f) m_Playhead = 0.0f;
        ImGui::SameLine();
        if (ImGui::Button(m_Playing ? "Pause" : "Play")) {
            if (TogglePlayback())
                SetStatus(true, m_Playing ? "Playback started." : "Playback paused.", "");
            else
                SetStatus(false, "", "Cannot start playback (duration must be > 0).");
        }
        ImGui::SameLine();
        if (ImGui::Button("Prev Frame")) {
            if (m_State.StepPlayheadByFrames(-1, m_Playhead))
                SetStatus(true, "Stepped back one frame.", "");
            else
                SetStatus(false, "", "Frame step failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Next Frame")) {
            if (m_State.StepPlayheadByFrames(1, m_Playhead))
                SetStatus(true, "Stepped forward one frame.", "");
            else
                SetStatus(false, "", "Frame step failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Prev Key")) {
            if (JumpToPreviousKeyframe())
                SetStatus(true, "Jumped to previous keyframe.", "");
            else
                SetStatus(false, "", "No previous keyframe.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Next Key")) {
            if (JumpToNextKeyframe())
                SetStatus(true, "Jumped to next keyframe.", "");
            else
                SetStatus(false, "", "No next keyframe.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Prev Marker")) {
            if (JumpToPreviousMarker())
                SetStatus(true, "Jumped to previous marker.", "");
            else
                SetStatus(false, "", "No previous marker.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Next Marker")) {
            if (JumpToNextMarker())
                SetStatus(true, "Jumped to next marker.", "");
            else
                SetStatus(false, "", "No next marker.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Snap Playhead")) {
            if (m_State.SnapPlayheadToFrame(m_Playhead))
                SetStatus(true, "Playhead snapped to frame.", "");
            else
                SetStatus(false, "", "Snap failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Recalc Duration")) {
            if (RecalculateTimelineDuration())
                SetStatus(true, "Duration recalculated.", "");
            else
                SetStatus(false, "", "Duration unchanged.");
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(70.0f);
        ImGui::InputFloat("Frame Rate", &m_FrameRateInput, 1.0f, 0.0f,
                          "%.0f");
        ImGui::SameLine();
        if (ImGui::Button("Set FPS")) {
            if (SetFrameRate(m_FrameRateInput))
                SetStatus(true, "Frame rate set.", "");
            else
                SetStatus(false, "", "Set frame rate failed.");
        }
        ImGui::SameLine();
        const char* loopLabels[] = {"Once", "Loop", "PingPong"};
        int loopIndex = 0;
        switch (m_State.Timeline().loopMode) {
            case AnimationLoopMode::Loop: loopIndex = 1; break;
            case AnimationLoopMode::PingPong: loopIndex = 2; break;
            default: loopIndex = 0; break;
        }
        ImGui::SetNextItemWidth(100.0f);
        if (ImGui::Combo("Loop Mode", &loopIndex, loopLabels,
                         IM_ARRAYSIZE(loopLabels))) {
            const AnimationLoopMode mode =
                loopIndex == 1 ? AnimationLoopMode::Loop
                : loopIndex == 2 ? AnimationLoopMode::PingPong
                                 : AnimationLoopMode::Once;
            if (SetLoopMode(mode))
                SetStatus(true, "Loop mode set.", "");
            else
                SetStatus(false, "", "Set loop mode failed.");
        }
        ImGui::SameLine();
        if (m_PlaybackRangeEnabled) {
            if (ImGui::Button("Clear Playback Range")) {
                ClearPlaybackRange();
                SetStatus(true, "Playback range cleared.", "");
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Auto Tangents")) {
            if (m_State.ApplyTangentPresetToAllTracks(
                    EditorAnimationTangentMode::Auto))
                SetStatus(true, "Auto tangents computed.", "");
            else
                SetStatus(false, "", "Auto tangents unavailable or failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Linear Tangents")) {
            if (m_State.ApplyTangentPresetToAllTracks(
                    EditorAnimationTangentMode::Linear))
                SetStatus(true, "Linear tangents applied.", "");
            else
                SetStatus(false, "", "No tracks with keyframes.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Key Auto")) {
            if (m_State.SetSelectedKeyframeTangentMode(
                    EditorAnimationTangentMode::Auto))
                SetStatus(true, "Key tangents set to Auto.", "");
            else
                SetStatus(false, "", "Key Auto failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Key Linear")) {
            if (m_State.SetSelectedKeyframeTangentMode(
                    EditorAnimationTangentMode::Linear))
                SetStatus(true, "Key tangents set to Linear.", "");
            else
                SetStatus(false, "", "Key Linear failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Key Stepped")) {
            if (m_State.SetSelectedKeyframeTangentMode(
                    EditorAnimationTangentMode::Stepped))
                SetStatus(true, "Key tangents set to Stepped.", "");
            else
                SetStatus(false, "", "Key Stepped failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Key Free")) {
            if (m_State.SetSelectedKeyframeTangentMode(
                    EditorAnimationTangentMode::Free))
                SetStatus(true, "Key tangents set to Free.", "");
            else
                SetStatus(false, "", "Key Free failed.");
        }
        if (ImGui::Button("Copy Key")) {
            if (m_State.CopySelectedKeyframe())
                SetStatus(true, "Keyframe copied.", "");
            else
                SetStatus(false, "", "No selected keyframe to copy.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Paste Key")) {
            uint32 trackId = m_State.GetSelection().trackId;
            if (trackId == 0u && !m_State.Timeline().tracks.empty())
                trackId = m_State.Timeline().tracks.front().id;
            if (trackId != 0u &&
                m_State.PasteKeyframeAt(trackId, m_Playhead))
                SetStatus(true, "Keyframe pasted at playhead.", "");
            else
                SetStatus(false, "", "Paste failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Duplicate Key")) {
            if (m_State.DuplicateSelectedKeyframe(0.5f))
                SetStatus(true, "Keyframe duplicated.", "");
            else
                SetStatus(false, "", "Duplicate failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Delete Key")) {
            if (m_State.DeleteSelectedKeyframe())
                SetStatus(true, "Keyframe deleted.", "");
            else
                SetStatus(false, "", "Delete failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Copy Track")) {
            if (m_State.CopySelectedTrack())
                SetStatus(true, "Track copied.", "");
            else
                SetStatus(false, "", "No selected track to copy.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Paste Track")) {
            if (m_State.PasteTrackAt(0.0f))
                SetStatus(true, "Track pasted.", "");
            else
                SetStatus(false, "", "Paste track failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Duplicate Track")) {
            if (m_State.DuplicateSelectedTrack(0.5f))
                SetStatus(true, "Track duplicated.", "");
            else
                SetStatus(false, "", "Duplicate track failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Delete Track")) {
            if (m_State.DeleteSelectedTrack())
                SetStatus(true, "Track deleted.", "");
            else
                SetStatus(false, "", "Delete track failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Track Up")) {
            if (m_State.MoveSelectedTrack(-1))
                SetStatus(true, "Track moved up.", "");
            else
                SetStatus(false, "", "Move track up failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Track Down")) {
            if (m_State.MoveSelectedTrack(1))
                SetStatus(true, "Track moved down.", "");
            else
                SetStatus(false, "", "Move track down failed.");
        }
    }

    void AnimationTimelinePanel::DrawTrackList() {
        ImGui::BeginChild("##TimelineTracks", ImVec2(0.0f, 0.0f), true);
        ImGui::Text("Tracks: %zu", m_State.Timeline().tracks.size());
        ImGui::Separator();
        for (const EditorAnimationTrack& track : m_State.Timeline().tracks) {
            ImGui::PushID(static_cast<int>(track.id));
            const std::string label =
                track.name + " (" + AnimationPropertyTypeName(track.type) +
                ") keys:" + std::to_string(track.keyframes.size());
            if (ImGui::Selectable(label.c_str(),
                                  m_State.GetSelection().trackId == track.id))
                m_State.SelectTrack(track.id);
            ImGui::SameLine();
            bool muted = track.muted;
            if (ImGui::Checkbox("Mute", &muted)) {
                if (m_State.SetTrackMuted(track.id, muted))
                    SetStatus(true, muted ? "Track muted." : "Track unmuted.",
                              "");
                else
                    SetStatus(false, "", "Mute track failed.");
            }
            ImGui::SameLine();
            bool solo = track.solo;
            if (ImGui::Checkbox("Solo", &solo)) {
                if (m_State.SetTrackSolo(track.id, solo))
                    SetStatus(true, solo ? "Track solo on." : "Track solo off.",
                              "");
                else
                    SetStatus(false, "", "Solo track failed.");
            }
            ImGui::SameLine();
            bool locked = track.locked;
            if (ImGui::Checkbox("Lock", &locked)) {
                if (m_State.SetTrackLocked(track.id, locked))
                    SetStatus(true, locked ? "Track locked." : "Track unlocked.",
                              "");
                else
                    SetStatus(false, "", "Lock track failed.");
            }
            ImGui::PopID();
        }
        // Keyframes of the selected track (selectable rows).
        const uint32 keyTrackId = m_State.GetSelection().trackId;
        if (keyTrackId != 0u) {
            const EditorAnimationTrack* keyTrack =
                FindEditorAnimationTrack(m_State.Timeline(), keyTrackId);
            if (keyTrack && !keyTrack->keyframes.empty()) {
                ImGui::Text("Keyframes: %zu", keyTrack->keyframes.size());
                for (const EditorAnimationKeyframe& key : keyTrack->keyframes) {
                    ImGui::PushID(static_cast<int>(key.id));
                    char keyLabel[96];
                    std::snprintf(keyLabel, sizeof(keyLabel),
                                  "Key #%u @ %.2f  v:%.2f", key.id, key.time,
                                  key.value[0]);
                    if (ImGui::Selectable(
                            keyLabel,
                            m_State.GetSelection().keyframeId == key.id))
                        m_State.SelectKeyframe(keyTrackId, key.id);
                    ImGui::PopID();
                }
            }
        }
        std::array<float32, 4> sampled{};
        if (m_State.GetSelection().trackId != 0u &&
            SampleSelectedTrackAtPlayhead(sampled)) {
            ImGui::Text("Sampled @ Playhead: (%.3f, %.3f, %.3f, %.3f)",
                        sampled[0], sampled[1], sampled[2], sampled[3]);
        }
        ImGui::Separator();
        ImGui::InputText("Track Name", m_TrackName, sizeof(m_TrackName));
        if (ImGui::Button("Add Track")) {
            if (m_State.AddTrack(m_TrackName,
                                 Engine::AnimationPropertyType::Float) != 0)
                SetStatus(true, "Track added.", "");
            else
                SetStatus(false, "", "Add track failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Rename Track")) {
            if (RenameSelectedTrack(m_TrackName))
                SetStatus(true, "Track renamed.", "");
            else
                SetStatus(false, "", "Rename track failed.");
        }
        // Interpolation combo reflects (and edits) the selected track.
        int interpIndex = 1;
        const uint32 selectedTrackId = m_State.GetSelection().trackId;
        if (selectedTrackId != 0u) {
            const EditorAnimationTrack* selectedTrack =
                FindEditorAnimationTrack(m_State.Timeline(), selectedTrackId);
            if (selectedTrack) {
                switch (selectedTrack->interpolation) {
                    case AnimationInterpolation::Step: interpIndex = 0; break;
                    case AnimationInterpolation::Smooth: interpIndex = 2; break;
                    default: interpIndex = 1; break;
                }
            }
        }
        const char* interpLabels[] = {"Step", "Linear", "Smooth"};
        if (ImGui::Combo("Interpolation", &interpIndex, interpLabels,
                         IM_ARRAYSIZE(interpLabels))) {
            const AnimationInterpolation mode =
                interpIndex == 0 ? AnimationInterpolation::Step
                : interpIndex == 2 ? AnimationInterpolation::Smooth
                                   : AnimationInterpolation::Linear;
            if (SetSelectedTrackInterpolation(mode))
                SetStatus(true, "Track interpolation set.", "");
            else
                SetStatus(false, "", "Set interpolation failed.");
        }
        ImGui::SameLine();
        ImGui::InputFloat("Key Time", &m_NewKeyTime, 0.1f, 0.0f, "%.2f");
        ImGui::SameLine();
        ImGui::InputFloat("Key Value", &m_NewKeyValue, 0.1f, 0.0f, "%.2f");
        if (ImGui::Button("Add Key To First Track")) {
            if (!m_State.Timeline().tracks.empty()) {
                const uint32 trackId = m_State.Timeline().tracks.front().id;
                std::array<float, 4> values{m_NewKeyValue, 0, 0, 1};
                if (m_State.AddKeyframe(trackId, m_NewKeyTime, values) != 0)
                    SetStatus(true, "Key added.", "");
                else
                    SetStatus(false, "", "Add key failed.");
            } else {
                SetStatus(false, "", "No track available.");
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Add Key To Selected Track")) {
            if (AddKeyToSelectedTrack(m_NewKeyTime, m_NewKeyValue))
                SetStatus(true, "Key added to selected track.", "");
            else
                SetStatus(false, "", "Add key to selected track failed.");
        }
        if (m_State.GetSelection().keyframeId != 0u) {
            ImGui::InputFloat("Key Move Time", &m_KeyMoveTime, 0.1f, 0.0f,
                              "%.2f");
            if (ImGui::Button("Move Keyframe")) {
                if (MoveSelectedKeyframe(m_KeyMoveTime))
                    SetStatus(true, "Keyframe moved.", "");
                else
                    SetStatus(false, "", "Move keyframe failed.");
            }
            ImGui::SameLine();
            ImGui::InputFloat4("Edit Key Value", m_KeyValue, "%.2f");
            if (ImGui::Button("Set Key Value")) {
                std::array<float, 4> values{m_KeyValue[0], m_KeyValue[1],
                                            m_KeyValue[2], m_KeyValue[3]};
                if (SetSelectedKeyframeValue(values))
                    SetStatus(true, "Keyframe value set.", "");
                else
                    SetStatus(false, "", "Set key value failed.");
            }
        }
        ImGui::InputText("Marker Name", m_MarkerName, sizeof(m_MarkerName));
        if (ImGui::Button("Add Marker")) {
            if (m_State.AddMarker(m_Playhead, m_MarkerName) != 0)
                SetStatus(true, "Marker added.", "");
            else
                SetStatus(false, "", "Add marker failed.");
        }
        ImGui::InputText("Range Name", m_RangeName, sizeof(m_RangeName));
        ImGui::InputFloat("Range Start", &m_RangeStart, 0.1f, 0.0f, "%.2f");
        ImGui::InputFloat("Range End", &m_RangeEnd, 0.1f, 0.0f, "%.2f");
        if (ImGui::Button("Add Range")) {
            if (AddRangeFromInputs(m_RangeName, m_RangeStart, m_RangeEnd))
                SetStatus(true, "Range added.", "");
            else
                SetStatus(false, "", "Add range failed.");
        }
        ImGui::Separator();
        ImGui::InputFloat("Trim Start", &m_TrimStart, 0.1f, 0.0f, "%.2f");
        ImGui::InputFloat("Trim End", &m_TrimEnd, 0.1f, 0.0f, "%.2f");
        if (ImGui::Button("Trim Track")) {
            if (m_State.TrimSelectedTrack(m_TrimStart, m_TrimEnd))
                SetStatus(true, "Track trimmed.", "");
            else
                SetStatus(false, "", "Trim failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Split @ Playhead")) {
            if (m_State.SplitSelectedTrackAt(m_Playhead))
                SetStatus(true, "Track split.", "");
            else
                SetStatus(false, "", "Split failed.");
        }
        ImGui::InputFloat("Retime Scale", &m_RetimeScale, 0.1f, 0.0f,
                          "%.2f");
        ImGui::InputFloat("Retime Offset", &m_RetimeOffset, 0.1f, 0.0f,
                          "%.2f");
        if (ImGui::Button("Retime Track")) {
            if (m_State.RetimeSelectedTrack(m_RetimeScale, m_RetimeOffset))
                SetStatus(true, "Track retimed.", "");
            else
                SetStatus(false, "", "Retime failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Retime Timeline")) {
            if (m_State.RetimeTimeline(m_RetimeScale, m_RetimeOffset))
                SetStatus(true, "Timeline retimed.", "");
            else
                SetStatus(false, "", "Retime timeline failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Reverse @ Duration")) {
            if (m_State.ReverseSelectedTrack(m_State.Timeline().duration))
                SetStatus(true, "Track reversed.", "");
            else
                SetStatus(false, "", "Reverse failed.");
        }
        ImGui::InputFloat("Quantize Step", &m_QuantizeStep, 0.05f, 0.0f,
                          "%.2f");
        if (ImGui::Button("Quantize Track")) {
            if (m_State.QuantizeSelectedTrack(m_QuantizeStep))
                SetStatus(true, "Track quantized.", "");
            else
                SetStatus(false, "", "Quantize failed.");
        }
        ImGui::SameLine();
        ImGui::InputFloat("Reduce Tol", &m_ReduceTolerance, 0.01f, 0.0f,
                          "%.3f");
        if (ImGui::Button("Reduce Track")) {
            if (m_State.ReduceSelectedTrack(m_ReduceTolerance))
                SetStatus(true, "Track reduced.", "");
            else
                SetStatus(false, "", "Reduce failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Snap Track to Frames")) {
            if (m_State.SnapSelectedTrackToFrames())
                SetStatus(true, "Track snapped to frames.", "");
            else
                SetStatus(false, "", "Snap track failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Snap All Tracks")) {
            if (m_State.SnapAllTracksToFrames())
                SetStatus(true, "All tracks snapped to frames.", "");
            else
                SetStatus(false, "", "Snap all tracks failed.");
        }
        ImGui::Separator();
        ImGui::InputFloat4("In Tangent", m_InTangent, "%.3f");
        ImGui::InputFloat4("Out Tangent", m_OutTangent, "%.3f");
        if (ImGui::Button("Apply Free Tangents")) {
            std::array<float, 4> inTangent{};
            std::array<float, 4> outTangent{};
            for (int i = 0; i < 4; ++i) {
                inTangent[i] = m_InTangent[i];
                outTangent[i] = m_OutTangent[i];
            }
            if (m_State.SetSelectedKeyframeTangentHandles(inTangent,
                                                          outTangent))
                SetStatus(true, "Free tangents applied.", "");
            else
                SetStatus(false, "", "Free tangents failed.");
        }
        ImGui::InputText("Event Name", m_EventName, sizeof(m_EventName));
        ImGui::InputText("Event Payload", m_EventPayload,
                         sizeof(m_EventPayload));
        if (ImGui::Button("Add Event @ Playhead")) {
            if (m_State.AddEvent(m_Playhead, m_EventName, m_EventPayload) != 0)
                SetStatus(true, "Event added.", "");
            else
                SetStatus(false, "", "Add event failed.");
        }
        ImGui::Separator();
        for (size_t i = 0; i < m_State.Timeline().markers.size(); ++i) {
            const EditorAnimationMarker& marker =
                m_State.Timeline().markers[i];
            ImGui::PushID(static_cast<int>(i));
            char label[96];
            std::snprintf(label, sizeof(label), "%s @ %.2f",
                         marker.name.c_str(), marker.time);
            if (ImGui::Selectable(
                    label,
                    m_State.GetSelection().markerId == marker.id))
                m_State.SelectMarker(marker.id);
            ImGui::SameLine();
            if (ImGui::SmallButton("x")) {
                m_State.RemoveMarker(marker.id);
                ImGui::PopID();
                break;
            }
            ImGui::PopID();
        }
        if (m_State.GetSelection().markerId != 0) {
            if (ImGui::Button("Move Marker to Playhead")) {
                if (m_State.MoveMarker(m_State.GetSelection().markerId,
                                       m_Playhead))
                    SetStatus(true, "Marker moved.", "");
                else
                    SetStatus(false, "", "Move marker failed.");
            }
            ImGui::SameLine();
            if (ImGui::Button("Rename Marker")) {
                if (m_State.SetMarkerName(m_State.GetSelection().markerId,
                                          m_MarkerName))
                    SetStatus(true, "Marker renamed.", "");
                else
                    SetStatus(false, "", "Rename marker failed.");
            }
        }
        for (size_t i = 0; i < m_State.Timeline().ranges.size(); ++i) {
            const EditorAnimationRange& range = m_State.Timeline().ranges[i];
            ImGui::PushID(static_cast<int>(1000 + i));
            char label[96];
            std::snprintf(label, sizeof(label), "%s [%.2f, %.2f]",
                          range.name.c_str(), range.startTime,
                          range.endTime);
            if (ImGui::Selectable(
                    label, m_State.GetSelection().rangeId == range.id))
                m_State.SelectRange(range.id);
            ImGui::SameLine();
            if (ImGui::SmallButton("x")) {
                m_State.RemoveRange(range.id);
                ImGui::PopID();
                break;
            }
            ImGui::PopID();
        }
        if (m_State.GetSelection().rangeId != 0) {
            if (ImGui::Button("Range to Playhead Span")) {
                if (m_State.SetRange(m_State.GetSelection().rangeId,
                                     0.0f, m_Playhead))
                    SetStatus(true, "Range updated.", "");
                else
                    SetStatus(false, "", "Update range failed.");
            }
            ImGui::SameLine();
            if (ImGui::Button("Use as Playback Range")) {
                if (UseSelectedRangeForPlayback())
                    SetStatus(true, "Selected range set as playback range.", "");
                else
                    SetStatus(false, "", "Range is empty or exceeds timeline.");
            }
            ImGui::SameLine();
            if (ImGui::Button("Rename Range")) {
                if (RenameSelectedRange(m_RangeName))
                    SetStatus(true, "Range renamed.", "");
                else
                    SetStatus(false, "", "Rename range failed.");
            }
        }
        for (size_t i = 0; i < m_State.Timeline().events.size(); ++i) {
            const EditorAnimationEvent& event = m_State.Timeline().events[i];
            ImGui::PushID(static_cast<int>(2000 + i));
            char label[128];
            std::snprintf(label, sizeof(label), "%s @ %.2f",
                          event.name.c_str(), event.time);
            if (ImGui::Selectable(label,
                                  m_State.GetSelection().eventId == event.id))
                m_State.SelectEvent(event.id);
            ImGui::SameLine();
            if (ImGui::SmallButton("x")) {
                m_State.RemoveEvent(event.id);
                ImGui::PopID();
                break;
            }
            ImGui::PopID();
        }
        if (m_State.GetSelection().eventId != 0u) {
            if (ImGui::Button("Move Event to Playhead")) {
                if (MoveSelectedEvent(m_Playhead))
                    SetStatus(true, "Event moved.", "");
                else
                    SetStatus(false, "", "Move event failed.");
            }
            ImGui::SameLine();
            if (ImGui::Button("Rename Event")) {
                if (RenameSelectedEvent(m_EventName))
                    SetStatus(true, "Event renamed.", "");
                else
                    SetStatus(false, "", "Rename event failed.");
            }
            ImGui::SameLine();
            if (ImGui::Button("Set Event Payload")) {
                if (SetSelectedEventPayload(m_EventPayload))
                    SetStatus(true, "Event payload set.", "");
                else
                    SetStatus(false, "", "Set event payload failed.");
            }
        }
        ImGui::EndChild();
    }

    void AnimationTimelinePanel::DrawTimeline() {
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        if (avail.x < 32.0f || avail.y < 32.0f) {
            ImGui::TextDisabled("Timeline too small.");
            return;
        }
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float width = avail.x;
        const float height = avail.y;
        dl->AddRectFilled(origin, ImVec2(origin.x + width, origin.y + height),
                          IM_COL32(24, 26, 31, 255));
        const float duration = (std::max)(0.01f, m_State.Timeline().duration);
        // Time ticks
        const int ticks = 10;
        for (int i = 0; i <= ticks; ++i) {
            const float t = duration * static_cast<float>(i) / static_cast<float>(ticks);
            const float x = origin.x + width * (t / duration);
            dl->AddLine(ImVec2(x, origin.y), ImVec2(x, origin.y + height),
                        IM_COL32(45, 49, 58, 255));
            char label[32];
            std::snprintf(label, sizeof(label), "%.1f", t);
            dl->AddText(ImVec2(x + 2.0f, origin.y + 2.0f),
                        IM_COL32(150, 155, 165, 255), label);
        }
        // Keyframes
        float row = 0.0f;
        const float rowHeight = 18.0f;
        for (const EditorAnimationTrack& track : m_State.Timeline().tracks) {
            for (const EditorAnimationKeyframe& key : track.keyframes) {
                const float x = origin.x + width * (key.time / duration);
                const float y = origin.y + 24.0f + row;
                dl->AddCircleFilled(ImVec2(x, y), 4.0f,
                                    IM_COL32(120, 180, 255, 255));
            }
            row += rowHeight;
        }
        // Markers
        for (const EditorAnimationMarker& marker : m_State.Timeline().markers) {
            const float x = origin.x + width * (marker.time / duration);
            dl->AddLine(ImVec2(x, origin.y), ImVec2(x, origin.y + height),
                        IM_COL32(255, 210, 90, 255), 2.0f);
        }
        // Playhead
        const float px = origin.x + width * (m_Playhead / duration);
        dl->AddLine(ImVec2(px, origin.y), ImVec2(px, origin.y + height),
                    IM_COL32(255, 80, 80, 255), 2.0f);
        // Click/drag anywhere on the timeline bar to scrub the playhead.
        ImGui::InvisibleButton("##TimelineScrubBar", ImVec2(width, height));
        if (ImGui::IsItemActive() || ImGui::IsItemClicked()) {
            const float localX = ImGui::GetIO().MousePos.x - origin.x;
            SetPlayheadFromTimelineBar(localX, width);
        }
    }

    void AnimationTimelinePanel::OnImGui() {
        if (!m_Visible) return;
        ImGui::SetNextWindowSize(ImVec2(1100.0f, 520.0f), ImGuiCond_FirstUseEver);
        if (!ImGui::Begin("Animation Timeline", &m_Visible)) {
            ImGui::End();
            return;
        }
        if (m_Playing) AdvancePlayback(ImGui::GetIO().DeltaTime);
        ImGui::PushStyleColor(ImGuiCol_Text,
                              m_StatusOk ? ImVec4(0.55f, 0.85f, 0.55f, 1.0f)
                                         : ImVec4(0.95f, 0.45f, 0.40f, 1.0f));
        ImGui::TextWrapped("%s", m_Status.c_str());
        ImGui::PopStyleColor();
        if (!m_SelectedName.empty())
            ImGui::TextDisabled("Selected mesh: %s", m_SelectedName.c_str());
        ImGui::Separator();
        if (ImGui::BeginTable("##AnimationTimelineWorkspace", 2,
                              ImGuiTableFlags_Resizable |
                                  ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableSetupColumn("Tracks", ImGuiTableColumnFlags_WidthFixed,
                                    300.0f);
            ImGui::TableSetupColumn("Timeline", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            DrawTrackList();
            ImGui::TableSetColumnIndex(1);
            DrawTimeline();
            ImGui::EndTable();
        }
        ImGui::End();
    }

} // namespace Animation
} // namespace Engine

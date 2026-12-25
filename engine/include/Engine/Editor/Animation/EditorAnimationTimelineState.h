#pragma once

/**
 * @file EditorAnimationTimelineState.h
 * @brief Undoable animation timeline editor controller (9.421).
 */

#include "Engine/Editor/Animation/EditorAnimationTimeline.h"
#include "Engine/Editor/Animation/EditorAnimationMarkers.h"
#include "Engine/Editor/Animation/EditorAnimationRetiming.h"
#include "Engine/Editor/Animation/EditorAnimationTangents.h"
#include "Engine/Editor/Animation/EditorAnimationFrames.h"
#include "Engine/Types.h"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace Engine {
namespace Animation {

    class EditorAnimationTimelineState {
    public:
        EditorAnimationTimelineState() = default;

        const EditorAnimationTimeline& Timeline() const { return m_Timeline; }
        EditorAnimationTimeline& Timeline() { return m_Timeline; }

        bool SetTimeline(const EditorAnimationTimeline& timeline) {
            if (!timeline.IsValid()) return false;
            m_Timeline = timeline;
            m_Selection.Clear();
            m_Undo.clear();
            m_Redo.clear();
            return true;
        }

        // ── Selection ──
        struct Selection {
            uint32 trackId = 0;
            uint32 keyframeId = 0;
            uint32 markerId = 0;
            uint32 rangeId = 0;
            uint32 eventId = 0;
            void Clear() { trackId = keyframeId = markerId = rangeId = eventId = 0; }
        };
        const Selection& GetSelection() const { return m_Selection; }
        Selection& GetSelection() { return m_Selection; }
        void ClearSelection() { m_Selection.Clear(); }
        bool SelectTrack(uint32 trackId) {
            if (!FindEditorAnimationTrack(m_Timeline, trackId)) return false;
            m_Selection.Clear();
            m_Selection.trackId = trackId;
            return true;
        }
        bool SelectKeyframe(uint32 trackId, uint32 keyframeId) {
            EditorAnimationTrack* track = FindEditorAnimationTrack(m_Timeline, trackId);
            if (!track || !FindEditorAnimationKeyframe(*track, keyframeId)) return false;
            m_Selection.Clear();
            m_Selection.trackId = trackId;
            m_Selection.keyframeId = keyframeId;
            return true;
        }

        // ── Undo / Redo ──
        bool CanUndo() const { return !m_Undo.empty(); }
        bool CanRedo() const { return !m_Redo.empty(); }
        size_t UndoDepth() const { return m_Undo.size(); }
        size_t RedoDepth() const { return m_Redo.size(); }

        bool Undo() {
            if (m_Undo.empty()) return false;
            m_Redo.push_back(m_Timeline);
            m_Timeline = m_Undo.back();
            m_Undo.pop_back();
            return true;
        }
        bool Redo() {
            if (m_Redo.empty()) return false;
            m_Undo.push_back(m_Timeline);
            m_Timeline = m_Redo.back();
            m_Redo.pop_back();
            return true;
        }

        // ── Track commands ──
        uint32 AddTrack(const std::string& name, AnimationPropertyType type) {
            EditorAnimationTimeline before = m_Timeline;
            const uint32 id = AddEditorAnimationTrack(m_Timeline, name, type);
            if (id == 0) { m_Timeline = before; return 0; }
            PushUndo(before);
            m_Redo.clear();
            return id;
        }
        bool RemoveTrack(uint32 trackId) {
            const EditorAnimationTrack* existing =
                FindEditorAnimationTrack(m_Timeline, trackId);
            if (existing && existing->locked) return false;
            EditorAnimationTimeline before = m_Timeline;
            if (!RemoveEditorAnimationTrack(m_Timeline, trackId)) return false;
            if (!m_Timeline.IsValid()) { m_Timeline = before; return false; }
            PushUndo(before);
            m_Redo.clear();
            if (m_Selection.trackId == trackId) m_Selection.Clear();
            return true;
        }
        bool RenameTrack(uint32 trackId, const std::string& name) {
            if (name.empty()) return false;
            EditorAnimationTrack* track = FindEditorAnimationTrack(m_Timeline, trackId);
            if (!track || track->locked) return false;
            EditorAnimationTimeline before = m_Timeline;
            track->name = name;
            if (!m_Timeline.IsValid()) { m_Timeline = before; return false; }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }
        bool SetTrackInterpolation(uint32 trackId, AnimationInterpolation mode) {
            EditorAnimationTrack* track = FindEditorAnimationTrack(m_Timeline, trackId);
            if (!track || track->locked) return false;
            EditorAnimationTimeline before = m_Timeline;
            track->interpolation = mode;
            if (!m_Timeline.IsValid()) { m_Timeline = before; return false; }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }

        // ── Track flag commands (9.519) ──
        // Mute excludes a track from pose sampling; solo restricts sampling
        // to solo tracks (when any track is solo); lock blocks edits to the
        // track (keyframes, rename, interpolation, trim/split, retime,
        // reorder, delete) until unlocked. Flags are persisted by the
        // timeline serializer already.
        bool SetTrackMuted(uint32 trackId, bool muted) {
            EditorAnimationTrack* track =
                FindEditorAnimationTrack(m_Timeline, trackId);
            if (!track || track->muted == muted) return false;
            EditorAnimationTimeline before = m_Timeline;
            track->muted = muted;
            if (!m_Timeline.IsValid()) { m_Timeline = before; return false; }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }
        bool SetTrackSolo(uint32 trackId, bool solo) {
            EditorAnimationTrack* track =
                FindEditorAnimationTrack(m_Timeline, trackId);
            if (!track || track->solo == solo) return false;
            EditorAnimationTimeline before = m_Timeline;
            track->solo = solo;
            if (!m_Timeline.IsValid()) { m_Timeline = before; return false; }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }
        bool SetTrackLocked(uint32 trackId, bool locked) {
            EditorAnimationTrack* track =
                FindEditorAnimationTrack(m_Timeline, trackId);
            if (!track || track->locked == locked) return false;
            EditorAnimationTimeline before = m_Timeline;
            track->locked = locked;
            if (!m_Timeline.IsValid()) { m_Timeline = before; return false; }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }
        bool IsTrackLocked(uint32 trackId) const {
            const EditorAnimationTrack* track =
                FindEditorAnimationTrack(m_Timeline, trackId);
            return track != nullptr && track->locked;
        }

        // ── Keyframe commands ──
        uint32 AddKeyframe(uint32 trackId, float32 time,
                           const std::array<float32, 4>& value) {
            EditorAnimationTrack* track = FindEditorAnimationTrack(m_Timeline, trackId);
            if (!track || track->locked || !std::isfinite(time)) return 0;
            const uint8 dim = track->Dimension();
            EditorAnimationKeyframe key;
            key.id = m_Timeline.nextKeyframeId++;
            key.time = time;
            key.value = value;
            key.dimension = dim;
            EditorAnimationTimeline before = m_Timeline;
            track->keyframes.push_back(key);
            SortEditorAnimationTrackKeyframes(*track);
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return 0;
            }
            PushUndo(before);
            m_Redo.clear();
            return key.id;
        }

        bool RemoveKeyframe(uint32 trackId, uint32 keyframeId) {
            EditorAnimationTrack* track = FindEditorAnimationTrack(m_Timeline, trackId);
            if (!track || track->locked) return false;
            EditorAnimationTimeline before = m_Timeline;
            for (size_t i = 0; i < track->keyframes.size(); ++i) {
                if (track->keyframes[i].id == keyframeId) {
                    track->keyframes.erase(track->keyframes.begin() +
                                          static_cast<std::ptrdiff_t>(i));
                    if (!m_Timeline.IsValid()) { m_Timeline = before; return false; }
                    PushUndo(before);
                    m_Redo.clear();
                    if (m_Selection.keyframeId == keyframeId) m_Selection.keyframeId = 0;
                    return true;
                }
            }
            return false;
        }

        bool MoveKeyframe(uint32 trackId, uint32 keyframeId, float32 newTime) {
            if (!std::isfinite(newTime)) return false;
            EditorAnimationTrack* track = FindEditorAnimationTrack(m_Timeline, trackId);
            if (!track || track->locked) return false;
            EditorAnimationKeyframe* key = FindEditorAnimationKeyframe(*track, keyframeId);
            if (!key) return false;
            EditorAnimationTimeline before = m_Timeline;
            key->time = newTime;
            SortEditorAnimationTrackKeyframes(*track);
            if (!m_Timeline.IsValid()) { m_Timeline = before; return false; }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }

        bool SetKeyframeValue(uint32 trackId, uint32 keyframeId,
                              const std::array<float32, 4>& value) {
            EditorAnimationTrack* track = FindEditorAnimationTrack(m_Timeline, trackId);
            if (!track || track->locked) return false;
            EditorAnimationKeyframe* key = FindEditorAnimationKeyframe(*track, keyframeId);
            if (!key) return false;
            for (uint8 i = 0; i < key->dimension; ++i)
                if (!std::isfinite(value[i])) return false;
            EditorAnimationTimeline before = m_Timeline;
            key->value = value;
            if (!m_Timeline.IsValid()) { m_Timeline = before; return false; }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }

        // ── Keyframe tangent commands (9.492) ──
        bool SetSelectedKeyframeTangentMode(EditorAnimationTangentMode mode) {
            if (m_Selection.trackId == 0 || m_Selection.keyframeId == 0)
                return false;
            EditorAnimationTrack* track =
                FindEditorAnimationTrack(m_Timeline, m_Selection.trackId);
            if (!track || track->locked) return false;
            EditorAnimationTimeline before = m_Timeline;
            if (!SetAnimationKeyTangentMode(*track, m_Selection.keyframeId,
                                            mode))
                return false;
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }
        bool SetSelectedKeyframeTangentHandles(
            const std::array<float32, 4>& inTangent,
            const std::array<float32, 4>& outTangent) {
            if (m_Selection.trackId == 0 || m_Selection.keyframeId == 0)
                return false;
            EditorAnimationTrack* track =
                FindEditorAnimationTrack(m_Timeline, m_Selection.trackId);
            if (!track || track->locked) return false;
            EditorAnimationTimeline before = m_Timeline;
            if (!SetAnimationKeyTangentHandles(*track, m_Selection.keyframeId,
                                               inTangent, outTangent))
                return false;
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }
        bool ApplyTangentPresetToAllTracks(EditorAnimationTangentMode mode) {
            EditorAnimationTimeline working = m_Timeline;
            bool applied = false;
            for (EditorAnimationTrack& track : working.tracks) {
                if (track.locked) continue; // locked tracks are skipped
                if (track.keyframes.empty()) continue;
                if (mode == EditorAnimationTangentMode::Auto &&
                    track.keyframes.size() < 2u)
                    continue;
                if (!ApplyAnimationTangentPreset(track, mode)) return false;
                applied = true;
            }
            if (!applied || !working.IsValid()) return false;
            PushUndo(m_Timeline);
            m_Redo.clear();
            m_Timeline = std::move(working);
            return true;
        }

        // ── Track trim / split (9.480) ──
        bool TrimSelectedTrack(float32 startTime, float32 endTime) {
            if (m_Selection.trackId == 0) return false;
            EditorAnimationTrack* track =
                FindEditorAnimationTrack(m_Timeline, m_Selection.trackId);
            if (!track || track->locked) return false;
            EditorAnimationTimeline before = m_Timeline;
            if (!TrimEditorAnimationTrack(*track, startTime, endTime))
                return false;
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            if (FindEditorAnimationKeyframe(*track, m_Selection.keyframeId) ==
                nullptr)
                m_Selection.keyframeId = 0;
            return true;
        }
        bool SplitSelectedTrackAt(float32 splitTime) {
            if (!std::isfinite(splitTime) || m_Selection.trackId == 0)
                return false;
            const EditorAnimationTrack* source =
                FindEditorAnimationTrack(m_Timeline, m_Selection.trackId);
            if (!source || source->locked || source->keyframes.empty())
                return false;
            EditorAnimationTrack left;
            EditorAnimationTrack right;
            if (!SplitEditorAnimationTrack(*source, splitTime, left, right))
                return false;
            if (left.keyframes.empty() || right.keyframes.empty()) return false;
            EditorAnimationTimeline before = m_Timeline;
            left.id = source->id;
            left.name = source->name + " (Left)";
            right.id = m_Timeline.nextTrackId++;
            std::string rightName = source->name + " (Right)";
            int suffix = 2;
            while (true) {
                bool exists = false;
                for (const EditorAnimationTrack& track : m_Timeline.tracks) {
                    if (track.name == rightName) {
                        exists = true;
                        break;
                    }
                }
                if (!exists) break;
                rightName = source->name + " (Right " +
                            std::to_string(suffix++) + ")";
            }
            right.name = rightName;
            for (EditorAnimationKeyframe& key : right.keyframes)
                key.id = m_Timeline.nextKeyframeId++;
            SortEditorAnimationTrackKeyframes(left);
            SortEditorAnimationTrackKeyframes(right);
            const uint32 rightId = right.id;
            *FindEditorAnimationTrack(m_Timeline, m_Selection.trackId) = left;
            m_Timeline.tracks.push_back(std::move(right));
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            m_Selection.Clear();
            m_Selection.trackId = rightId;
            return true;
        }

        // ── Track retime / reverse / quantize / reduce (9.481) ──
        bool RetimeSelectedTrack(float32 scale, float32 offset) {
            if (m_Selection.trackId == 0 || !std::isfinite(scale) ||
                !std::isfinite(offset) || scale <= 0.0f ||
                (scale == 1.0f && offset == 0.0f))
                return false;
            EditorAnimationTrack* track =
                FindEditorAnimationTrack(m_Timeline, m_Selection.trackId);
            if (!track || track->locked) return false;
            EditorAnimationTimeline before = m_Timeline;
            if (!RetimeEditorAnimationTrack(*track, scale, offset)) return false;
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            if (FindEditorAnimationKeyframe(*track, m_Selection.keyframeId) ==
                nullptr)
                m_Selection.keyframeId = 0;
            return true;
        }
        bool ReverseSelectedTrack(float32 duration) {
            if (m_Selection.trackId == 0 || !std::isfinite(duration) ||
                duration < 0.0f)
                return false;
            EditorAnimationTrack* track =
                FindEditorAnimationTrack(m_Timeline, m_Selection.trackId);
            if (!track || track->locked || track->keyframes.size() < 2u)
                return false;
            EditorAnimationTimeline before = m_Timeline;
            if (!ReverseEditorAnimationTrack(*track, duration)) return false;
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }
        bool QuantizeSelectedTrack(float32 step) {
            if (m_Selection.trackId == 0 || !std::isfinite(step) ||
                step <= 0.0f)
                return false;
            EditorAnimationTrack* track =
                FindEditorAnimationTrack(m_Timeline, m_Selection.trackId);
            if (!track || track->locked) return false;
            EditorAnimationTimeline before = m_Timeline;
            if (!QuantizeEditorAnimationTrack(*track, step)) return false;
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            if (FindEditorAnimationKeyframe(*track, m_Selection.keyframeId) ==
                nullptr)
                m_Selection.keyframeId = 0;
            return true;
        }
        bool ReduceSelectedTrack(float32 tolerance) {
            if (m_Selection.trackId == 0 || !std::isfinite(tolerance) ||
                tolerance < 0.0f)
                return false;
            EditorAnimationTrack* track =
                FindEditorAnimationTrack(m_Timeline, m_Selection.trackId);
            if (!track || track->locked) return false;
            const size_t beforeCount = track->keyframes.size();
            EditorAnimationTimeline before = m_Timeline;
            if (!ReduceEditorAnimationTrack(*track, tolerance)) return false;
            if (track->keyframes.size() >= beforeCount) {
                m_Timeline = before;
                return false;
            }
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            if (FindEditorAnimationKeyframe(*track, m_Selection.keyframeId) ==
                nullptr)
                m_Selection.keyframeId = 0;
            return true;
        }

        // ── Frame grid commands (9.511) ──
        bool SnapPlayheadToFrame(float32& playhead) {
            float32 snapped = 0.0f;
            if (!SnapEditorAnimationTimeToFrame(playhead,
                                                 m_Timeline.frameRate,
                                                 snapped))
                return false;
            if (snapped == playhead) return false;
            playhead = snapped;
            return true;
        }
        bool StepPlayheadByFrames(int64 frames, float32& playhead) {
            float32 stepped = 0.0f;
            if (!StepEditorAnimationTimeByFrames(playhead,
                                                 m_Timeline.frameRate,
                                                 frames, stepped))
                return false;
            if (stepped == playhead) return false;
            playhead = stepped;
            return true;
        }
        bool SnapSelectedTrackToFrames() {
            if (m_Selection.trackId == 0) return false;
            EditorAnimationTrack* track =
                FindEditorAnimationTrack(m_Timeline, m_Selection.trackId);
            if (!track || track->locked || track->keyframes.empty())
                return false;
            EditorAnimationTimeline before = m_Timeline;
            if (!SnapEditorAnimationTrackToFrames(*track,
                                                   m_Timeline.frameRate))
                return false;
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }
        bool SnapAllTracksToFrames() {
            EditorAnimationTimeline working = m_Timeline;
            bool changed = false;
            for (EditorAnimationTrack& track : working.tracks) {
                if (track.locked) continue; // locked tracks are skipped
                if (track.keyframes.empty()) continue;
                if (!SnapEditorAnimationTrackToFrames(track,
                                                       working.frameRate))
                    continue;
                changed = true;
            }
            if (!changed || !working.IsValid()) return false;
            PushUndo(m_Timeline);
            m_Redo.clear();
            m_Timeline = std::move(working);
            return true;
        }

        // ── Timeline-level retime (9.522) ──
        // Retimes the whole timeline (every track's keyframes, markers,
        // events and ranges) with time' = time * scale + offset and scales
        // the duration the same way. Rejects non-finite scale/offset,
        // scale <= 0, the identity transform, negative key times and invalid
        // results without pushing undo history.
        bool RetimeTimeline(float32 scale, float32 offset) {
            if (!std::isfinite(scale) || scale <= 0.0f ||
                !std::isfinite(offset) || (scale == 1.0f && offset == 0.0f))
                return false;
            EditorAnimationTimeline working = m_Timeline;
            if (!RetimingEditorAnimationTimeline(working, scale, offset))
                return false;
            working.duration = working.duration * scale + offset;
            if (!std::isfinite(working.duration) || working.duration < 0.0f)
                return false;
            if (!working.IsValid()) return false;
            PushUndo(m_Timeline);
            m_Redo.clear();
            m_Timeline = std::move(working);
            return true;
        }

        // ── Marker / range / event commands (9.508) ──
        bool SelectMarker(uint32 markerId) {
            for (const EditorAnimationMarker& marker :
                 m_Timeline.markers) {
                if (marker.id == markerId) {
                    m_Selection.Clear();
                    m_Selection.markerId = markerId;
                    return true;
                }
            }
            return false;
        }
        bool MoveMarker(uint32 markerId, float32 newTime) {
            if (!std::isfinite(newTime)) return false;
            EditorAnimationMarker* marker = nullptr;
            for (EditorAnimationMarker& entry : m_Timeline.markers) {
                if (entry.id == markerId) {
                    marker = &entry;
                    break;
                }
            }
            if (!marker) return false;
            if (marker->time == newTime) return false; // no-op
            EditorAnimationTimeline before = m_Timeline;
            marker->time = newTime;
            SortEditorAnimationMarkers(m_Timeline.markers);
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }
        bool SetMarkerName(uint32 markerId, const std::string& name) {
            if (name.empty()) return false;
            EditorAnimationMarker* marker = nullptr;
            for (EditorAnimationMarker& entry : m_Timeline.markers) {
                if (entry.id == markerId) {
                    marker = &entry;
                    break;
                }
            }
            if (!marker || marker->name == name) return false;
            EditorAnimationTimeline before = m_Timeline;
            marker->name = name;
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }
        bool SelectRange(uint32 rangeId) {
            for (const EditorAnimationRange& range : m_Timeline.ranges) {
                if (range.id == rangeId) {
                    m_Selection.Clear();
                    m_Selection.rangeId = rangeId;
                    return true;
                }
            }
            return false;
        }
        bool SetRange(uint32 rangeId, float32 newStart, float32 newEnd) {
            if (!std::isfinite(newStart) || !std::isfinite(newEnd) ||
                newStart > newEnd)
                return false;
            EditorAnimationRange* range = nullptr;
            for (EditorAnimationRange& entry : m_Timeline.ranges) {
                if (entry.id == rangeId) {
                    range = &entry;
                    break;
                }
            }
            if (!range) return false;
            if (range->startTime == newStart && range->endTime == newEnd)
                return false; // no-op
            EditorAnimationTimeline before = m_Timeline;
            range->startTime = newStart;
            range->endTime = newEnd;
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }

        // ── Event editing / range naming (9.530) ──
        bool SetRangeName(uint32 rangeId, const std::string& name) {
            if (name.empty()) return false;
            EditorAnimationRange* range = nullptr;
            for (EditorAnimationRange& entry : m_Timeline.ranges) {
                if (entry.id == rangeId) {
                    range = &entry;
                    break;
                }
            }
            if (!range || range->name == name) return false;
            EditorAnimationTimeline before = m_Timeline;
            range->name = name;
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }
        bool SelectEvent(uint32 eventId) {
            for (const EditorAnimationEvent& event : m_Timeline.events) {
                if (event.id == eventId) {
                    m_Selection.Clear();
                    m_Selection.eventId = eventId;
                    return true;
                }
            }
            return false;
        }
        bool MoveEvent(uint32 eventId, float32 newTime) {
            if (!std::isfinite(newTime)) return false;
            EditorAnimationEvent* event = nullptr;
            for (EditorAnimationEvent& entry : m_Timeline.events) {
                if (entry.id == eventId) {
                    event = &entry;
                    break;
                }
            }
            if (!event || event->time == newTime) return false; // no-op
            EditorAnimationTimeline before = m_Timeline;
            event->time = newTime;
            SortEditorAnimationEvents(m_Timeline.events);
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }
        bool SetEventName(uint32 eventId, const std::string& name) {
            if (name.empty()) return false;
            EditorAnimationEvent* event = nullptr;
            for (EditorAnimationEvent& entry : m_Timeline.events) {
                if (entry.id == eventId) {
                    event = &entry;
                    break;
                }
            }
            if (!event || event->name == name) return false;
            EditorAnimationTimeline before = m_Timeline;
            event->name = name;
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }
        bool SetEventPayload(uint32 eventId, const std::string& payload) {
            EditorAnimationEvent* event = nullptr;
            for (EditorAnimationEvent& entry : m_Timeline.events) {
                if (entry.id == eventId) {
                    event = &entry;
                    break;
                }
            }
            if (!event || event->payload == payload) return false;
            EditorAnimationTimeline before = m_Timeline;
            event->payload = payload;
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }

        // ── Marker / range / event commands (legacy) ──
        uint32 AddMarker(float32 time, const std::string& name) {
            if (!std::isfinite(time) || name.empty()) return 0;
            EditorAnimationTimeline before = m_Timeline;
            EditorAnimationMarker marker;
            marker.id = m_Timeline.nextMarkerId++;
            marker.time = time;
            marker.name = name;
            m_Timeline.markers.push_back(marker);
            SortEditorAnimationMarkers(m_Timeline.markers);
            if (!m_Timeline.IsValid()) { m_Timeline = before; return 0; }
            PushUndo(before);
            m_Redo.clear();
            return marker.id;
        }
        bool RemoveMarker(uint32 id) {
            EditorAnimationTimeline before = m_Timeline;
            for (size_t i = 0; i < m_Timeline.markers.size(); ++i) {
                if (m_Timeline.markers[i].id == id) {
                    m_Timeline.markers.erase(m_Timeline.markers.begin() +
                                            static_cast<std::ptrdiff_t>(i));
                    if (!m_Timeline.IsValid()) { m_Timeline = before; return false; }
                    PushUndo(before);
                    m_Redo.clear();
                    return true;
                }
            }
            return false;
        }
        bool RemoveRange(uint32 id) {
            EditorAnimationTimeline before = m_Timeline;
            for (size_t i = 0; i < m_Timeline.ranges.size(); ++i) {
                if (m_Timeline.ranges[i].id == id) {
                    m_Timeline.ranges.erase(m_Timeline.ranges.begin() +
                                            static_cast<std::ptrdiff_t>(i));
                    if (!m_Timeline.IsValid()) { m_Timeline = before; return false; }
                    PushUndo(before);
                    m_Redo.clear();
                    return true;
                }
            }
            return false;
        }
        bool RemoveEvent(uint32 id) {
            EditorAnimationTimeline before = m_Timeline;
            for (size_t i = 0; i < m_Timeline.events.size(); ++i) {
                if (m_Timeline.events[i].id == id) {
                    m_Timeline.events.erase(m_Timeline.events.begin() +
                                            static_cast<std::ptrdiff_t>(i));
                    if (!m_Timeline.IsValid()) { m_Timeline = before; return false; }
                    PushUndo(before);
                    m_Redo.clear();
                    return true;
                }
            }
            return false;
        }
        uint32 AddRange(float32 start, float32 end, const std::string& name) {
            if (!std::isfinite(start) || !std::isfinite(end) || start > end ||
                name.empty())
                return 0;
            EditorAnimationTimeline before = m_Timeline;
            EditorAnimationRange range;
            range.id = m_Timeline.nextRangeId++;
            range.startTime = start;
            range.endTime = end;
            range.name = name;
            m_Timeline.ranges.push_back(range);
            if (!m_Timeline.IsValid()) { m_Timeline = before; return 0; }
            PushUndo(before);
            m_Redo.clear();
            return range.id;
        }
        uint32 AddEvent(float32 time, const std::string& name,
                        const std::string& payload = {}) {
            if (!std::isfinite(time) || name.empty()) return 0;
            EditorAnimationTimeline before = m_Timeline;
            EditorAnimationEvent event;
            event.id = m_Timeline.nextEventId++;
            event.time = time;
            event.name = name;
            event.payload = payload;
            m_Timeline.events.push_back(event);
            SortEditorAnimationEvents(m_Timeline.events);
            if (!m_Timeline.IsValid()) { m_Timeline = before; return 0; }
            PushUndo(before);
            m_Redo.clear();
            return event.id;
        }

        // ── Keyframe clipboard / duplicate (9.477) ──
        bool HasKeyframeClipboard() const { return m_HasKeyframeClipboard; }
        bool CopySelectedKeyframe() {
            if (m_Selection.trackId == 0 || m_Selection.keyframeId == 0)
                return false;
            EditorAnimationTrack* track =
                FindEditorAnimationTrack(m_Timeline, m_Selection.trackId);
            if (!track) return false;
            EditorAnimationKeyframe* key =
                FindEditorAnimationKeyframe(*track, m_Selection.keyframeId);
            if (!key || !key->IsValid()) return false;
            m_KeyframeClipboard = *key;
            m_HasKeyframeClipboard = true;
            return true;
        }
        bool PasteKeyframeAt(uint32 trackId, float32 time) {
            if (!m_HasKeyframeClipboard || !std::isfinite(time)) return false;
            EditorAnimationTrack* track =
                FindEditorAnimationTrack(m_Timeline, trackId);
            if (!track ||
                track->Dimension() != m_KeyframeClipboard.dimension)
                return false;
            EditorAnimationTimeline before = m_Timeline;
            uint32 targetId = 0;
            EditorAnimationKeyframe* existing = nullptr;
            for (EditorAnimationKeyframe& key : track->keyframes) {
                if (std::fabs(key.time - time) <= 1e-6f) {
                    existing = &key;
                    break;
                }
            }
            if (existing) {
                const uint32 existingId = existing->id;
                *existing = m_KeyframeClipboard;
                existing->id = existingId;
                existing->time = time;
                existing->selected = true;
                targetId = existingId;
            } else {
                EditorAnimationKeyframe created = m_KeyframeClipboard;
                created.id = m_Timeline.nextKeyframeId++;
                created.time = time;
                created.selected = true;
                targetId = created.id;
                track->keyframes.push_back(created);
                SortEditorAnimationTrackKeyframes(*track);
            }
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            m_Selection.Clear();
            m_Selection.trackId = trackId;
            m_Selection.keyframeId = targetId;
            return true;
        }
        bool DuplicateSelectedKeyframe(float32 timeOffset) {
            if (!std::isfinite(timeOffset) || timeOffset == 0.0f) return false;
            if (m_Selection.trackId == 0 || m_Selection.keyframeId == 0)
                return false;
            EditorAnimationTrack* track =
                FindEditorAnimationTrack(m_Timeline, m_Selection.trackId);
            if (!track) return false;
            const EditorAnimationKeyframe* source =
                FindEditorAnimationKeyframe(*track, m_Selection.keyframeId);
            if (!source || !source->IsValid()) return false;
            EditorAnimationTimeline before = m_Timeline;
            EditorAnimationKeyframe created = *source;
            created.time = source->time + timeOffset;
            if (!std::isfinite(created.time)) return false;
            created.id = m_Timeline.nextKeyframeId++;
            created.selected = true;
            const uint32 newId = created.id;
            track->keyframes.push_back(created);
            SortEditorAnimationTrackKeyframes(*track);
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            m_Selection.keyframeId = newId;
            return true;
        }
        bool DeleteSelectedKeyframe() {
            if (m_Selection.trackId == 0 || m_Selection.keyframeId == 0)
                return false;
            return RemoveKeyframe(m_Selection.trackId, m_Selection.keyframeId);
        }

        // ── Track clipboard / duplicate (9.479) ──
        bool HasTrackClipboard() const { return m_HasTrackClipboard; }
        bool CopySelectedTrack() {
            if (m_Selection.trackId == 0) return false;
            const EditorAnimationTrack* track =
                FindEditorAnimationTrack(m_Timeline, m_Selection.trackId);
            if (!track || !track->IsValid()) return false;
            m_TrackClipboard = *track;
            m_HasTrackClipboard = true;
            return true;
        }
        bool PasteTrackAt(float32 timeOffset) {
            if (!m_HasTrackClipboard || !std::isfinite(timeOffset))
                return false;
            EditorAnimationTimeline before = m_Timeline;
            EditorAnimationTrack created = m_TrackClipboard;
            created.id = m_Timeline.nextTrackId++;
            created.name = MakeUniqueTrackName(m_Timeline,
                                               m_TrackClipboard.name);
            for (EditorAnimationKeyframe& key : created.keyframes) {
                key.id = m_Timeline.nextKeyframeId++;
                key.time += timeOffset;
                key.selected = false;
                if (!std::isfinite(key.time)) {
                    m_Timeline = before;
                    return false;
                }
            }
            SortEditorAnimationTrackKeyframes(created);
            m_Timeline.tracks.push_back(std::move(created));
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            m_Selection.Clear();
            m_Selection.trackId = m_Timeline.tracks.back().id;
            return true;
        }
        bool DuplicateSelectedTrack(float32 timeOffset) {
            if (!std::isfinite(timeOffset) || m_Selection.trackId == 0)
                return false;
            const EditorAnimationTrack* source =
                FindEditorAnimationTrack(m_Timeline, m_Selection.trackId);
            if (!source || !source->IsValid()) return false;
            EditorAnimationTimeline before = m_Timeline;
            EditorAnimationTrack created = *source;
            created.id = m_Timeline.nextTrackId++;
            created.name = MakeUniqueTrackName(m_Timeline, source->name);
            for (EditorAnimationKeyframe& key : created.keyframes) {
                key.id = m_Timeline.nextKeyframeId++;
                key.time += timeOffset;
                key.selected = false;
                if (!std::isfinite(key.time)) {
                    m_Timeline = before;
                    return false;
                }
            }
            SortEditorAnimationTrackKeyframes(created);
            const uint32 newTrackId = created.id;
            m_Timeline.tracks.push_back(std::move(created));
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            m_Selection.Clear();
            m_Selection.trackId = newTrackId;
            return true;
        }
        bool DeleteSelectedTrack() {
            if (m_Selection.trackId == 0) return false;
            return RemoveTrack(m_Selection.trackId);
        }
        bool MoveSelectedTrack(int delta) {
            if (m_Selection.trackId == 0 || delta == 0) return false;
            size_t index = 0;
            bool found = false;
            for (size_t i = 0; i < m_Timeline.tracks.size(); ++i) {
                if (m_Timeline.tracks[i].id == m_Selection.trackId) {
                    index = i;
                    found = true;
                    break;
                }
            }
            if (!found) return false;
            if (m_Timeline.tracks[index].locked) return false;
            const size_t newIndex = delta < 0
                                         ? (index > 0 ? index - 1 : index)
                                         : (index + 1 < m_Timeline.tracks.size()
                                                ? index + 1
                                                : index);
            if (newIndex == index) return false; // already at the edge
            EditorAnimationTimeline before = m_Timeline;
            if (delta < 0)
                std::rotate(m_Timeline.tracks.begin() +
                                static_cast<std::ptrdiff_t>(index - 1),
                            m_Timeline.tracks.begin() +
                                static_cast<std::ptrdiff_t>(index),
                            m_Timeline.tracks.begin() +
                                static_cast<std::ptrdiff_t>(index + 1));
            else
                std::rotate(m_Timeline.tracks.begin() +
                                static_cast<std::ptrdiff_t>(index),
                            m_Timeline.tracks.begin() +
                                static_cast<std::ptrdiff_t>(index + 1),
                            m_Timeline.tracks.begin() +
                                static_cast<std::ptrdiff_t>(index + 2));
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }

        // ── Duration ──
        float32 RecalculateDuration() {
            EditorAnimationTimeline before = m_Timeline;
            const float32 value = RecalculateEditorAnimationDuration(m_Timeline);
            if (!m_Timeline.IsValid()) { m_Timeline = before; return before.duration; }
            if (value == before.duration) {
                // No-op: keep the timeline and don't push undo history.
                m_Timeline = std::move(before);
                return value;
            }
            PushUndo(before);
            m_Redo.clear();
            return value;
        }

        // ── Playback settings (9.539) ──
        bool SetFrameRate(float32 frameRate) {
            if (!std::isfinite(frameRate) || frameRate <= 0.0f) return false;
            if (m_Timeline.frameRate == frameRate) return false; // no-op
            EditorAnimationTimeline before = m_Timeline;
            m_Timeline.frameRate = frameRate;
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }
        bool SetLoopMode(AnimationLoopMode mode) {
            if (m_Timeline.loopMode == mode) return false; // no-op
            EditorAnimationTimeline before = m_Timeline;
            m_Timeline.loopMode = mode;
            if (!m_Timeline.IsValid()) {
                m_Timeline = before;
                return false;
            }
            PushUndo(before);
            m_Redo.clear();
            return true;
        }

    private:
        static std::string MakeUniqueTrackName(
            const EditorAnimationTimeline& timeline,
            const std::string& base) {
            std::string normalized = base;
            const std::string copySuffix = " Copy";
            if (normalized.size() > copySuffix.size() &&
                normalized.compare(normalized.size() - copySuffix.size(),
                                   copySuffix.size(), copySuffix) == 0) {
                normalized.resize(normalized.size() - copySuffix.size());
            }
            std::string candidate = normalized + " Copy";
            int suffix = 2;
            while (true) {
                bool exists = false;
                for (const EditorAnimationTrack& track : timeline.tracks) {
                    if (track.name == candidate) {
                        exists = true;
                        break;
                    }
                }
                if (!exists) return candidate;
                candidate = normalized + " Copy " + std::to_string(suffix++);
            }
        }

        void PushUndo(const EditorAnimationTimeline& snapshot) {
            m_Undo.push_back(snapshot);
            const size_t limit = 128;
            if (m_Undo.size() > limit) m_Undo.pop_front();
        }

        EditorAnimationTimeline m_Timeline;
        Selection m_Selection;
        bool m_HasKeyframeClipboard = false;
        EditorAnimationKeyframe m_KeyframeClipboard;
        bool m_HasTrackClipboard = false;
        EditorAnimationTrack m_TrackClipboard;
        std::deque<EditorAnimationTimeline> m_Undo;
        std::deque<EditorAnimationTimeline> m_Redo;
    };

} // namespace Animation
} // namespace Engine

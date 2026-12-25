#pragma once

/**
 * @file EditorAnimationTimeline.h
 * @brief Pure animation timeline editor data model (9.420).
 *
 * Deterministic, GL/ImGui-free model shared by the animation timeline
 * editor: tracks, typed keyframes, markers, ranges, events, playback
 * settings and validation. Mutators are fail-closed and never store
 * non-finite values; keyframes are kept time-sorted within each track.
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"
#include "Engine/Animation/AnimationKeyFrame.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace Engine {
namespace Animation {

    enum class EditorAnimationTangentMode : uint8 {
        Auto,
        Free,
        Linear,
        Stepped,
        Constant
    };

    struct EditorAnimationKeyframe {
        uint32 id = 0;
        float32 time = 0.0f;
        std::array<float32, 4> value{0.0f, 0.0f, 0.0f, 1.0f};
        std::array<float32, 4> inTangent{0.0f, 0.0f, 0.0f, 0.0f};
        std::array<float32, 4> outTangent{0.0f, 0.0f, 0.0f, 0.0f};
        EditorAnimationTangentMode inMode = EditorAnimationTangentMode::Auto;
        EditorAnimationTangentMode outMode = EditorAnimationTangentMode::Auto;
        bool selected = false;
        uint8 dimension = 1; // 1..4

        bool IsValid() const {
            if (id == 0 || dimension == 0 || dimension > 4) return false;
            if (!std::isfinite(time)) return false;
            for (uint8 i = 0; i < dimension; ++i) {
                if (!std::isfinite(value[i]) || !std::isfinite(inTangent[i]) ||
                    !std::isfinite(outTangent[i]))
                    return false;
            }
            return true;
        }
    };

    struct EditorAnimationTrack {
        uint32 id = 0;
        std::string name;
        std::string targetPath;
        std::string property;
        AnimationPropertyType type = AnimationPropertyType::Float;
        AnimationInterpolation interpolation = AnimationInterpolation::Linear;
        std::vector<EditorAnimationKeyframe> keyframes;
        bool muted = false;
        bool solo = false;
        bool locked = false;
        uint32 color = 0xFF4C9AFFu;
        float32 minValue = 0.0f;
        float32 maxValue = 1.0f;

        uint8 Dimension() const {
            switch (type) {
                case AnimationPropertyType::Float: return 1;
                case AnimationPropertyType::Vec2: return 2;
                case AnimationPropertyType::Vec3: return 3;
                case AnimationPropertyType::Vec4: return 4;
            }
            return 1;
        }

        bool IsValid() const {
            if (id == 0 || name.empty()) return false;
            for (const EditorAnimationKeyframe& key : keyframes) {
                if (!key.IsValid()) return false;
                if (key.dimension != Dimension()) return false;
            }
            // sorted by time
            for (size_t i = 1; i < keyframes.size(); ++i) {
                if (keyframes[i - 1].time > keyframes[i].time + 1e-9f)
                    return false;
            }
            return std::isfinite(minValue) && std::isfinite(maxValue) &&
                   minValue <= maxValue;
        }
    };

    struct EditorAnimationMarker {
        uint32 id = 0;
        float32 time = 0.0f;
        std::string name;
        uint32 color = 0xFFFFD166u;
        bool IsValid() const {
            return id != 0 && std::isfinite(time) && !name.empty();
        }
    };

    struct EditorAnimationRange {
        uint32 id = 0;
        float32 startTime = 0.0f;
        float32 endTime = 0.0f;
        std::string name;
        bool IsValid() const {
            return id != 0 && std::isfinite(startTime) && std::isfinite(endTime) &&
                   startTime <= endTime && !name.empty();
        }
    };

    struct EditorAnimationEvent {
        uint32 id = 0;
        float32 time = 0.0f;
        std::string name;
        std::string payload;
        bool IsValid() const {
            return id != 0 && std::isfinite(time) && !name.empty();
        }
    };

    struct EditorAnimationTimeline {
        std::string name = "Timeline";
        float32 duration = 0.0f;
        float32 frameRate = 30.0f;
        AnimationLoopMode loopMode = AnimationLoopMode::Once;
        std::vector<EditorAnimationTrack> tracks;
        std::vector<EditorAnimationMarker> markers;
        std::vector<EditorAnimationRange> ranges;
        std::vector<EditorAnimationEvent> events;
        uint32 nextTrackId = 1;
        uint32 nextKeyframeId = 1;
        uint32 nextMarkerId = 1;
        uint32 nextRangeId = 1;
        uint32 nextEventId = 1;

        bool IsValid() const {
            if (name.empty() || !std::isfinite(duration) || duration < 0.0f ||
                !std::isfinite(frameRate) || frameRate <= 0.0f)
                return false;
            for (const EditorAnimationTrack& track : tracks)
                if (!track.IsValid()) return false;
            for (const EditorAnimationMarker& marker : markers)
                if (!marker.IsValid()) return false;
            for (const EditorAnimationRange& range : ranges)
                if (!range.IsValid()) return false;
            for (const EditorAnimationEvent& event : events)
                if (!event.IsValid()) return false;
            // Unique ids within each collection. IDs are not required to be
            // globally unique across different entity kinds.
            auto hasDuplicates = [](const std::vector<uint32>& values) {
                std::vector<uint32> sorted = values;
                std::sort(sorted.begin(), sorted.end());
                return std::adjacent_find(sorted.begin(), sorted.end()) !=
                       sorted.end();
            };
            std::vector<uint32> trackIds, markerIds, rangeIds, eventIds;
            for (const EditorAnimationTrack& track : tracks) trackIds.push_back(track.id);
            for (const EditorAnimationMarker& marker : markers) markerIds.push_back(marker.id);
            for (const EditorAnimationRange& range : ranges) rangeIds.push_back(range.id);
            for (const EditorAnimationEvent& event : events) eventIds.push_back(event.id);
            if (hasDuplicates(trackIds) || hasDuplicates(markerIds) ||
                hasDuplicates(rangeIds) || hasDuplicates(eventIds))
                return false;
            return true;
        }
    };

    // ── Pure helpers ───────────────────────────────────────────────────

    inline bool ValidateEditorAnimationTimeline(const EditorAnimationTimeline& timeline) {
        return timeline.IsValid();
    }

    inline EditorAnimationTrack* FindEditorAnimationTrack(EditorAnimationTimeline& timeline,
                                                         uint32 trackId) {
        for (EditorAnimationTrack& track : timeline.tracks)
            if (track.id == trackId) return &track;
        return nullptr;
    }

    inline const EditorAnimationTrack* FindEditorAnimationTrack(
        const EditorAnimationTimeline& timeline, uint32 trackId) {
        for (const EditorAnimationTrack& track : timeline.tracks)
            if (track.id == trackId) return &track;
        return nullptr;
    }

    inline EditorAnimationKeyframe* FindEditorAnimationKeyframe(
        EditorAnimationTrack& track, uint32 keyframeId) {
        for (EditorAnimationKeyframe& key : track.keyframes)
            if (key.id == keyframeId) return &key;
        return nullptr;
    }

    inline void SortEditorAnimationTrackKeyframes(EditorAnimationTrack& track) {
        std::sort(track.keyframes.begin(), track.keyframes.end(),
                  [](const EditorAnimationKeyframe& a,
                     const EditorAnimationKeyframe& b) {
                      if (a.time != b.time) return a.time < b.time;
                      return a.id < b.id;
                  });
    }

    /// Finds the nearest keyframe time strictly after @p time across active
    /// tracks (muted tracks skipped; when any track is soloed only solo tracks
    /// count). @p trackId restricts the search to one track when non-zero.
    /// Invalid timelines/times and missing matches return false and leave
    /// @p outTime untouched.
    inline bool FindNextEditorAnimationKeyframeTime(
        const EditorAnimationTimeline& timeline, float32 time,
        float32& outTime, uint32 trackId = 0u) {
        if (!ValidateEditorAnimationTimeline(timeline) || !std::isfinite(time))
            return false;
        const bool anySolo = std::any_of(
            timeline.tracks.begin(), timeline.tracks.end(),
            [](const EditorAnimationTrack& track) { return track.solo; });
        bool found = false;
        float32 best = 0.0f;
        for (const EditorAnimationTrack& track : timeline.tracks) {
            if (trackId != 0u && track.id != trackId) continue;
            if (track.muted) continue;
            if (anySolo && !track.solo) continue;
            for (const EditorAnimationKeyframe& key : track.keyframes) {
                if (!(key.time > time)) continue;
                if (!found || key.time < best) {
                    best = key.time;
                    found = true;
                }
            }
        }
        if (!found) return false;
        outTime = best;
        return true;
    }

    /// Finds the nearest keyframe time strictly before @p time with the same
    /// active-track (mute/solo) and optional track restrictions as
    /// FindNextEditorAnimationKeyframeTime.
    inline bool FindPreviousEditorAnimationKeyframeTime(
        const EditorAnimationTimeline& timeline, float32 time,
        float32& outTime, uint32 trackId = 0u) {
        if (!ValidateEditorAnimationTimeline(timeline) || !std::isfinite(time))
            return false;
        const bool anySolo = std::any_of(
            timeline.tracks.begin(), timeline.tracks.end(),
            [](const EditorAnimationTrack& track) { return track.solo; });
        bool found = false;
        float32 best = 0.0f;
        for (const EditorAnimationTrack& track : timeline.tracks) {
            if (trackId != 0u && track.id != trackId) continue;
            if (track.muted) continue;
            if (anySolo && !track.solo) continue;
            for (const EditorAnimationKeyframe& key : track.keyframes) {
                if (!(key.time < time)) continue;
                if (!found || key.time > best) {
                    best = key.time;
                    found = true;
                }
            }
        }
        if (!found) return false;
        outTime = best;
        return true;
    }

    /// Finds the nearest marker time strictly after @p time.
    inline bool FindNextEditorAnimationMarkerTime(
        const EditorAnimationTimeline& timeline, float32 time,
        float32& outTime) {
        if (!ValidateEditorAnimationTimeline(timeline) || !std::isfinite(time))
            return false;
        bool found = false;
        float32 best = 0.0f;
        for (const EditorAnimationMarker& marker : timeline.markers) {
            if (!(marker.time > time)) continue;
            if (!found || marker.time < best) {
                best = marker.time;
                found = true;
            }
        }
        if (!found) return false;
        outTime = best;
        return true;
    }

    /// Finds the nearest marker time strictly before @p time.
    inline bool FindPreviousEditorAnimationMarkerTime(
        const EditorAnimationTimeline& timeline, float32 time,
        float32& outTime) {
        if (!ValidateEditorAnimationTimeline(timeline) || !std::isfinite(time))
            return false;
        bool found = false;
        float32 best = 0.0f;
        for (const EditorAnimationMarker& marker : timeline.markers) {
            if (!(marker.time < time)) continue;
            if (!found || marker.time > best) {
                best = marker.time;
                found = true;
            }
        }
        if (!found) return false;
        outTime = best;
        return true;
    }

    inline float32 RecalculateEditorAnimationDuration(
        EditorAnimationTimeline& timeline) {
        float32 maxTime = 0.0f;
        for (const EditorAnimationTrack& track : timeline.tracks) {
            if (!track.keyframes.empty())
                maxTime = (std::max)(maxTime, track.keyframes.back().time);
        }
        for (const EditorAnimationMarker& marker : timeline.markers)
            maxTime = (std::max)(maxTime, marker.time);
        for (const EditorAnimationEvent& event : timeline.events)
            maxTime = (std::max)(maxTime, event.time);
        for (const EditorAnimationRange& range : timeline.ranges)
            maxTime = (std::max)(maxTime, range.endTime);
        if (maxTime > timeline.duration) timeline.duration = maxTime;
        if (timeline.duration < 0.0f) timeline.duration = 0.0f;
        return timeline.duration;
    }

    inline uint32 AddEditorAnimationTrack(EditorAnimationTimeline& timeline,
                                          const std::string& name,
                                          AnimationPropertyType type) {
        if (name.empty() || timeline.nextTrackId == 0) return 0;
        EditorAnimationTrack track;
        track.id = timeline.nextTrackId++;
        track.name = name;
        track.type = type;
        timeline.tracks.push_back(track);
        if (!timeline.IsValid()) {
            timeline.tracks.pop_back();
            --timeline.nextTrackId;
            return 0;
        }
        return track.id;
    }

    inline bool RemoveEditorAnimationTrack(EditorAnimationTimeline& timeline,
                                           uint32 trackId) {
        for (size_t i = 0; i < timeline.tracks.size(); ++i) {
            if (timeline.tracks[i].id == trackId) {
                timeline.tracks.erase(timeline.tracks.begin() +
                                     static_cast<std::ptrdiff_t>(i));
                return true;
            }
        }
        return false;
    }

} // namespace Animation
} // namespace Engine

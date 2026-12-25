#pragma once

/**
 * @file EditorAnimationMarkers.h
 * @brief Markers, ranges, events, trim and split helpers (9.423).
 */

#include "Engine/Editor/Animation/EditorAnimationTimeline.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Engine {
namespace Animation {

    inline void SortEditorAnimationMarkers(std::vector<EditorAnimationMarker>& markers) {
        std::sort(markers.begin(), markers.end(),
                  [](const EditorAnimationMarker& a, const EditorAnimationMarker& b) {
                      if (a.time != b.time) return a.time < b.time;
                      return a.id < b.id;
                  });
    }

    inline void SortEditorAnimationEvents(std::vector<EditorAnimationEvent>& events) {
        std::sort(events.begin(), events.end(),
                  [](const EditorAnimationEvent& a, const EditorAnimationEvent& b) {
                      if (a.time != b.time) return a.time < b.time;
                      return a.id < b.id;
                  });
    }

    inline bool TrimEditorAnimationTrack(EditorAnimationTrack& track,
                                         float32 startTime, float32 endTime) {
        if (!std::isfinite(startTime) || !std::isfinite(endTime) ||
            startTime > endTime)
            return false;
        std::vector<EditorAnimationKeyframe> kept;
        for (const EditorAnimationKeyframe& key : track.keyframes) {
            if (key.time >= startTime - 1e-9f && key.time <= endTime + 1e-9f)
                kept.push_back(key);
        }
        if (kept.size() == track.keyframes.size()) return false;
        track.keyframes = std::move(kept);
        SortEditorAnimationTrackKeyframes(track);
        return true;
    }

    inline bool SplitEditorAnimationTrack(const EditorAnimationTrack& source,
                                          float32 splitTime,
                                          EditorAnimationTrack& left,
                                          EditorAnimationTrack& right) {
        if (!std::isfinite(splitTime)) return false;
        left = source;
        right = source;
        left.keyframes.clear();
        right.keyframes.clear();
        left.name = source.name + " (Left)";
        right.name = source.name + " (Right)";
        for (const EditorAnimationKeyframe& key : source.keyframes) {
            if (key.time <= splitTime + 1e-9f) {
                EditorAnimationKeyframe copy = key;
                left.keyframes.push_back(copy);
            }
            if (key.time >= splitTime - 1e-9f) {
                EditorAnimationKeyframe copy = key;
                copy.time = (std::max)(0.0f, copy.time - splitTime);
                right.keyframes.push_back(copy);
            }
        }
        // Avoid duplicate boundary key in both if exact; keep in left only.
        if (!left.keyframes.empty() && !right.keyframes.empty() &&
            std::fabs(left.keyframes.back().time + splitTime -
                      right.keyframes.front().time - splitTime) < 1e-9f) {
            // remove first from right if duplicate time at boundary
            if (right.keyframes.size() > 1)
                right.keyframes.erase(right.keyframes.begin());
            else
                right.keyframes.clear();
        }
        SortEditorAnimationTrackKeyframes(left);
        SortEditorAnimationTrackKeyframes(right);
        return true;
    }

    inline bool RemoveMarkersInRange(std::vector<EditorAnimationMarker>& markers,
                                    float32 startTime, float32 endTime) {
        if (!std::isfinite(startTime) || !std::isfinite(endTime) ||
            startTime > endTime)
            return false;
        const size_t before = markers.size();
        std::vector<EditorAnimationMarker> kept;
        for (const EditorAnimationMarker& marker : markers) {
            if (marker.time < startTime - 1e-9f || marker.time > endTime + 1e-9f)
                kept.push_back(marker);
        }
        markers = std::move(kept);
        return markers.size() != before;
    }

    inline std::vector<EditorAnimationEvent> EventsAtTime(
        const std::vector<EditorAnimationEvent>& events, float32 time,
        float32 tolerance = 1e-4f) {
        std::vector<EditorAnimationEvent> result;
        if (!std::isfinite(time) || tolerance < 0.0f) return result;
        for (const EditorAnimationEvent& event : events) {
            if (std::fabs(event.time - time) <= tolerance)
                result.push_back(event);
        }
        return result;
    }

    /// Collects events crossed while moving from @p fromTime to @p toTime:
    /// forward motion (toTime > fromTime) selects `fromTime < time <= toTime`;
    /// backward motion selects `toTime <= time < fromTime` (arrival included,
    /// departure excluded). Results are sorted by time then id. Invalid
    /// non-finite inputs or ordering return false and leave @p outEvents
    /// untouched; equal times produce an empty success.
    inline bool CollectEditorAnimationEventsCrossed(
        const std::vector<EditorAnimationEvent>& events, float32 fromTime,
        float32 toTime, std::vector<EditorAnimationEvent>& outEvents) {
        if (!std::isfinite(fromTime) || !std::isfinite(toTime)) return false;
        std::vector<EditorAnimationEvent> result;
        if (toTime > fromTime) {
            for (const EditorAnimationEvent& event : events) {
                if (event.time > fromTime && event.time <= toTime)
                    result.push_back(event);
            }
        } else if (toTime < fromTime) {
            for (const EditorAnimationEvent& event : events) {
                if (event.time >= toTime && event.time < fromTime)
                    result.push_back(event);
            }
        }
        std::sort(result.begin(), result.end(),
                  [](const EditorAnimationEvent& a,
                     const EditorAnimationEvent& b) {
                      if (a.time != b.time) return a.time < b.time;
                      return a.id < b.id;
                  });
        outEvents = std::move(result);
        return true;
    }

} // namespace Animation
} // namespace Engine

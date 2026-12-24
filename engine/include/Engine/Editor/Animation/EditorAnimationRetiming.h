#pragma once

/**
 * @file EditorAnimationRetiming.h
 * @brief Retiming, reverse, quantize and key reduction helpers (9.424).
 */

#include "Engine/Editor/Animation/EditorAnimationTimeline.h"
#include "Engine/Editor/Animation/EditorAnimationSampling.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Engine {
namespace Animation {

    inline bool RetimeEditorAnimationTrack(EditorAnimationTrack& track,
                                           float32 scale, float32 offset) {
        if (!std::isfinite(scale) || scale <= 0.0f ||
            !std::isfinite(offset))
            return false;
        for (EditorAnimationKeyframe& key : track.keyframes) {
            key.time = key.time * scale + offset;
            if (!std::isfinite(key.time) || key.time < 0.0f) return false;
        }
        SortEditorAnimationTrackKeyframes(track);
        return track.IsValid();
    }

    inline bool ReverseEditorAnimationTrack(EditorAnimationTrack& track,
                                            float32 duration) {
        if (!std::isfinite(duration) || duration < 0.0f) return false;
        for (EditorAnimationKeyframe& key : track.keyframes) {
            key.time = duration - key.time;
            if (key.time < 0.0f) key.time = 0.0f;
        }
        SortEditorAnimationTrackKeyframes(track);
        return track.IsValid();
    }

    inline bool QuantizeEditorAnimationTrack(EditorAnimationTrack& track,
                                             float32 step) {
        if (!std::isfinite(step) || step <= 0.0f) return false;
        for (EditorAnimationKeyframe& key : track.keyframes) {
            key.time = std::round(key.time / step) * step;
            if (key.time < 0.0f) key.time = 0.0f;
        }
        // merge exact duplicate times by keeping first
        std::vector<EditorAnimationKeyframe> merged;
        for (const EditorAnimationKeyframe& key : track.keyframes) {
            if (!merged.empty() &&
                std::fabs(merged.back().time - key.time) <= 1e-9f)
                continue;
            merged.push_back(key);
        }
        track.keyframes = std::move(merged);
        SortEditorAnimationTrackKeyframes(track);
        return track.IsValid();
    }

    inline bool ReduceEditorAnimationTrack(EditorAnimationTrack& track,
                                           float32 tolerance) {
        if (!std::isfinite(tolerance) || tolerance < 0.0f) return false;
        if (track.keyframes.size() <= 2) return true;
        std::vector<EditorAnimationKeyframe> reduced;
        reduced.push_back(track.keyframes.front());
        for (size_t i = 1; i + 1 < track.keyframes.size(); ++i) {
            // Temporarily remove key and compare sampled value.
            std::vector<EditorAnimationKeyframe> without = reduced;
            // Build track without candidate to sample at candidate time.
            EditorAnimationTrack temp = track;
            temp.keyframes = reduced;
            temp.keyframes.push_back(track.keyframes.back());
            std::sort(temp.keyframes.begin(), temp.keyframes.end(),
                      [](const EditorAnimationKeyframe& a,
                         const EditorAnimationKeyframe& b) {
                          return a.time < b.time;
                      });
            std::array<float32, 4> sampled{};
            if (!SampleEditorAnimationTrack(temp, track.keyframes[i].time,
                                           sampled)) {
                reduced.push_back(track.keyframes[i]);
                continue;
            }
            float32 maxError = 0.0f;
            const uint8 dim = track.Dimension();
            for (uint8 d = 0; d < dim; ++d)
                maxError = (std::max)(maxError,
                                     std::fabs(sampled[d] -
                                               track.keyframes[i].value[d]));
            if (maxError > tolerance)
                reduced.push_back(track.keyframes[i]);
        }
        reduced.push_back(track.keyframes.back());
        // Remove duplicates
        std::vector<EditorAnimationKeyframe> unique;
        for (const EditorAnimationKeyframe& key : reduced) {
            if (!unique.empty() &&
                unique.back().id == key.id)
                continue;
            unique.push_back(key);
        }
        track.keyframes = std::move(unique);
        SortEditorAnimationTrackKeyframes(track);
        return track.IsValid();
    }

    inline bool RetimingEditorAnimationTimeline(EditorAnimationTimeline& timeline,
                                               float32 scale, float32 offset) {
        if (!std::isfinite(scale) || scale <= 0.0f ||
            !std::isfinite(offset))
            return false;
        EditorAnimationTimeline before = timeline;
        for (EditorAnimationTrack& track : timeline.tracks) {
            if (!RetimeEditorAnimationTrack(track, scale, offset)) {
                timeline = before;
                return false;
            }
        }
        for (EditorAnimationMarker& marker : timeline.markers) {
            marker.time = marker.time * scale + offset;
        }
        for (EditorAnimationEvent& event : timeline.events) {
            event.time = event.time * scale + offset;
        }
        for (EditorAnimationRange& range : timeline.ranges) {
            range.startTime = range.startTime * scale + offset;
            range.endTime = range.endTime * scale + offset;
        }
        if (!timeline.IsValid()) {
            timeline = before;
            return false;
        }
        return true;
    }

} // namespace Animation
} // namespace Engine

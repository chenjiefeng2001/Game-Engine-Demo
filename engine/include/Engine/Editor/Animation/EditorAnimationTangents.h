#pragma once

/**
 * @file EditorAnimationTangents.h
 * @brief Auto tangent computation and tangent presets for keyframe tracks (9.476).
 *
 * Tangents follow the sampler's normalized-segment Hermite convention:
 * inTangent/outTangent are derivatives with respect to the normalized
 * segment parameter (0..1), so a key's outTangent scales by the following
 * segment duration and its inTangent by the preceding segment duration.
 */

#include "Engine/Editor/Animation/EditorAnimationTimeline.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Engine {
namespace Animation {

    /// Computes Catmull-Rom style auto tangents for keys whose in/out mode is
    /// Auto. Free/Linear/Stepped/Constant modes are left untouched. Requires
    /// a valid track with at least two keyframes and at least one Auto
    /// tangent updated; returns false otherwise.
    inline bool ComputeAutoAnimationTangents(EditorAnimationTrack& track) {
        if (!track.IsValid() || track.keyframes.size() < 2u) return false;
        const uint8 dimension = track.Dimension();
        bool updatedAny = false;
        const size_t keyCount = track.keyframes.size();
        for (size_t i = 0; i < keyCount; ++i) {
            EditorAnimationKeyframe& key = track.keyframes[i];
            const bool autoIn =
                key.inMode == EditorAnimationTangentMode::Auto;
            const bool autoOut =
                key.outMode == EditorAnimationTangentMode::Auto;
            if (!autoIn && !autoOut) continue;
            const float32 prevDt =
                i > 0 ? key.time - track.keyframes[i - 1].time : 0.0f;
            const float32 nextDt =
                i + 1 < keyCount ? track.keyframes[i + 1].time - key.time
                                 : 0.0f;
            for (uint8 d = 0; d < dimension; ++d) {
                float32 slope = 0.0f;
                if (i > 0 && i + 1 < keyCount) {
                    const float32 totalDt =
                        track.keyframes[i + 1].time -
                        track.keyframes[i - 1].time;
                    if (totalDt > 1e-8f) {
                        slope =
                            (track.keyframes[i + 1].value[d] -
                             track.keyframes[i - 1].value[d]) /
                            totalDt;
                    }
                } else if (i == 0 && nextDt > 1e-8f) {
                    slope = (track.keyframes[1].value[d] - key.value[d]) /
                            nextDt;
                } else if (i + 1 == keyCount && prevDt > 1e-8f) {
                    slope = (key.value[d] -
                             track.keyframes[i - 1].value[d]) /
                            prevDt;
                }
                if (!std::isfinite(slope)) return false;
                if (autoOut) {
                    key.outTangent[d] = nextDt > 0.0f ? slope * nextDt : 0.0f;
                    if (!std::isfinite(key.outTangent[d])) return false;
                    updatedAny = true;
                }
                if (autoIn) {
                    key.inTangent[d] = prevDt > 0.0f ? slope * prevDt : 0.0f;
                    if (!std::isfinite(key.inTangent[d])) return false;
                    updatedAny = true;
                }
            }
        }
        return updatedAny;
    }

    /// Applies a tangent mode to every key of a track (both in/out modes).
    /// Linear/Stepped/Constant zeroes tangents; Auto recomputes automatic
    /// tangents; Free keeps existing numeric tangents while setting modes.
    inline bool ApplyAnimationTangentPreset(
        EditorAnimationTrack& track, EditorAnimationTangentMode mode) {
        if (!track.IsValid() || track.keyframes.empty()) return false;
        const EditorAnimationTrack before = track;
        for (EditorAnimationKeyframe& key : track.keyframes) {
            key.inMode = mode;
            key.outMode = mode;
            if (mode == EditorAnimationTangentMode::Linear ||
                mode == EditorAnimationTangentMode::Stepped ||
                mode == EditorAnimationTangentMode::Constant) {
                key.inTangent = {0.0f, 0.0f, 0.0f, 0.0f};
                key.outTangent = {0.0f, 0.0f, 0.0f, 0.0f};
            }
        }
        if (mode == EditorAnimationTangentMode::Auto &&
            !ComputeAutoAnimationTangents(track)) {
            track = before;
            return false;
        }
        if (!track.IsValid()) {
            track = before;
            return false;
        }
        return true;
    }

    /// Sets one keyframe's in/out tangent modes. Linear/Stepped/Constant
    /// zeroes both numeric tangents; Auto recomputes automatic tangents for
    /// the whole track (requires at least two keyframes); Free keeps the
    /// existing numeric tangents. Fail-closed: restores @p track on failure.
    inline bool SetAnimationKeyTangentMode(
        EditorAnimationTrack& track, uint32 keyframeId,
        EditorAnimationTangentMode mode) {
        if (!track.IsValid()) return false;
        EditorAnimationKeyframe* key =
            FindEditorAnimationKeyframe(track, keyframeId);
        if (!key) return false;
        const EditorAnimationTrack before = track;
        key->inMode = mode;
        key->outMode = mode;
        if (mode == EditorAnimationTangentMode::Linear ||
            mode == EditorAnimationTangentMode::Stepped ||
            mode == EditorAnimationTangentMode::Constant) {
            key->inTangent = {0.0f, 0.0f, 0.0f, 0.0f};
            key->outTangent = {0.0f, 0.0f, 0.0f, 0.0f};
        }
        if (mode == EditorAnimationTangentMode::Auto &&
            !ComputeAutoAnimationTangents(track)) {
            track = before;
            return false;
        }
        if (!track.IsValid()) {
            track = before;
            return false;
        }
        return true;
    }

    /// Sets explicit free in/out tangent handles for one keyframe and marks
    /// both modes Free. Rejects invalid track/key or non-finite values in
    /// the track's dimension; restores @p track on failure.
    inline bool SetAnimationKeyTangentHandles(
        EditorAnimationTrack& track, uint32 keyframeId,
        const std::array<float32, 4>& inTangent,
        const std::array<float32, 4>& outTangent) {
        if (!track.IsValid()) return false;
        EditorAnimationKeyframe* key =
            FindEditorAnimationKeyframe(track, keyframeId);
        if (!key) return false;
        const uint8 dimension = track.Dimension();
        for (uint8 d = 0; d < dimension; ++d) {
            if (!std::isfinite(inTangent[d]) ||
                !std::isfinite(outTangent[d]))
                return false;
        }
        const EditorAnimationTrack before = track;
        key->inTangent = inTangent;
        key->outTangent = outTangent;
        key->inMode = EditorAnimationTangentMode::Free;
        key->outMode = EditorAnimationTangentMode::Free;
        if (!track.IsValid()) {
            track = before;
            return false;
        }
        return true;
    }

} // namespace Animation
} // namespace Engine

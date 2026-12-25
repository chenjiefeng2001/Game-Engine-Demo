#pragma once

/**
 * @file EditorAnimationFrames.h
 * @brief Frame-rate time conversion and snapping helpers (9.511).
 *
 * Mainstream timeline editors step and snap times on the frame grid
 * defined by the timeline's frame rate. All helpers are deterministic and
 * fail-closed on non-finite input or invalid rates.
 */

#include "Engine/Editor/Animation/EditorAnimationTimeline.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Engine {
namespace Animation {

    /// Frame duration for @p frameRate (seconds per frame); 0 for invalid
    /// rates.
    inline float32 EditorAnimationFrameDuration(float32 frameRate) {
        if (!std::isfinite(frameRate) || frameRate <= 0.0f) return 0.0f;
        return 1.0f / frameRate;
    }

    /// Frame index of @p time (floor). Returns false for non-finite input
    /// or an invalid rate and leaves @p outFrame untouched.
    inline bool EditorAnimationTimeToFrame(float32 time, float32 frameRate,
                                           int64& outFrame) {
        if (!std::isfinite(time) || !std::isfinite(frameRate) ||
            frameRate <= 0.0f)
            return false;
        const float64 frames =
            std::floor(static_cast<float64>(time) *
                       static_cast<float64>(frameRate));
        if (!std::isfinite(frames) || frames < -1e15 ||
            frames > 1e15)
            return false;
        outFrame = static_cast<int64>(frames);
        return true;
    }

    /// Time of frame @p frame. Returns false for invalid rates or an
    /// out-of-range frame index.
    inline bool EditorAnimationFrameToTime(int64 frame, float32 frameRate,
                                           float32& outTime) {
        if (!std::isfinite(frameRate) || frameRate <= 0.0f) return false;
        if (frame > 1000000000000LL || frame < -1000000000000LL)
            return false;
        const float64 seconds =
            static_cast<float64>(frame) /
            static_cast<float64>(frameRate);
        const float32 result = static_cast<float32>(seconds);
        if (!std::isfinite(result)) return false;
        outTime = result;
        return true;
    }

    /// Snaps @p time to the nearest frame boundary. Returns false for
    /// non-finite input or invalid rates and leaves @p outTime untouched.
    inline bool SnapEditorAnimationTimeToFrame(float32 time,
                                                float32 frameRate,
                                                float32& outTime) {
        if (!std::isfinite(time)) return false;
        const float32 duration = EditorAnimationFrameDuration(frameRate);
        if (duration <= 0.0f) return false;
        const float64 snapped =
            std::round(static_cast<float64>(time) /
                       static_cast<float64>(duration)) *
            static_cast<float64>(duration);
        const float32 result = static_cast<float32>(snapped);
        if (!std::isfinite(result)) return false;
        outTime = result;
        return true;
    }

    /// Steps @p time by @p frames (negative steps backwards). The result
    /// stays on the frame grid when the input time is already snapped.
    inline bool StepEditorAnimationTimeByFrames(float32 time,
                                                float32 frameRate,
                                                int64 frames,
                                                float32& outTime) {
        int64 baseFrame = 0;
        if (!EditorAnimationTimeToFrame(time, frameRate, baseFrame))
            return false;
        // Step from the rounded frame index so the result lands on the
        // grid even when the input time sits between frames.
        const float64 rounded =
            std::round(static_cast<float64>(time) *
                       static_cast<float64>(frameRate));
        if (!std::isfinite(rounded) || rounded < -1e15 || rounded > 1e15)
            return false;
        const int64 stepped =
            static_cast<int64>(rounded) + frames;
        return EditorAnimationFrameToTime(stepped, frameRate, outTime);
    }

    /// Snaps every keyframe of @p track to the frame grid. Returns false
    /// for invalid tracks/rates or when nothing changes; the track is
    /// left untouched on failure.
    inline bool SnapEditorAnimationTrackToFrames(
        EditorAnimationTrack& track, float32 frameRate) {
        if (!track.IsValid()) return false;
        const float32 duration = EditorAnimationFrameDuration(frameRate);
        if (duration <= 0.0f) return false;
        bool changed = false;
        for (EditorAnimationKeyframe& key : track.keyframes) {
            float32 snapped = 0.0f;
            if (!SnapEditorAnimationTimeToFrame(key.time, frameRate,
                                                snapped))
                return false;
            if (snapped != key.time) changed = true;
            key.time = snapped;
        }
        if (!changed) return false;
        SortEditorAnimationTrackKeyframes(track);
        if (!track.IsValid()) return false;
        return true;
    }

} // namespace Animation
} // namespace Engine

#pragma once

/**
 * @file EditorAnimationSampling.h
 * @brief Deterministic animation track sampling and interpolation (9.422).
 */

#include "Engine/Editor/Animation/EditorAnimationTimeline.h"
#include "Engine/Animation/AnimationKeyFrame.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace Engine {
namespace Animation {

    inline float32 WrapEditorAnimationTime(float32 time, float32 duration,
                                          AnimationLoopMode mode) {
        if (!std::isfinite(time) || !std::isfinite(duration) || duration <= 0.0f)
            return 0.0f;
        if (mode == AnimationLoopMode::Once) {
            if (time < 0.0f) return 0.0f;
            if (time > duration) return duration;
            return time;
        }
        if (mode == AnimationLoopMode::Loop) {
            float32 wrapped = std::fmod(time, duration);
            if (wrapped < 0.0f) wrapped += duration;
            return wrapped;
        }
        // PingPong
        const float32 period = duration * 2.0f;
        float32 t = std::fmod(time, period);
        if (t < 0.0f) t += period;
        if (t > duration) t = period - t;
        return t;
    }

    /// Advances a playhead by @p deltaSeconds under @p loopMode.
    /// Once clamps to duration, sets @p reachedEnd and stops at the end; Loop
    /// wraps modulo duration; PingPong advances along @p direction (+1 forward,
    /// -1 backward), reflects at 0/duration and updates direction on bounce so
    /// pause/resume preserves travel direction. Rejects non-finite values,
    /// deltaSeconds <= 0, duration <= 0 or negative playhead, leaving outputs
    /// untouched.
    inline bool AdvanceEditorAnimationPlayhead(
        float32& playhead, float32& direction, float32 deltaSeconds,
        float32 duration, AnimationLoopMode loopMode, bool& reachedEnd) {
        reachedEnd = false;
        if (!std::isfinite(playhead) || !std::isfinite(direction) ||
            !std::isfinite(deltaSeconds) || deltaSeconds <= 0.0f ||
            !std::isfinite(duration) || duration <= 0.0f || playhead < 0.0f)
            return false;
        const float32 candidate = playhead + deltaSeconds;
        if (!std::isfinite(candidate)) return false;
        if (loopMode == AnimationLoopMode::Once) {
            if (candidate >= duration) {
                playhead = duration;
                reachedEnd = true;
            } else {
                playhead = candidate;
            }
            return true;
        }
        if (loopMode == AnimationLoopMode::Loop) {
            playhead = WrapEditorAnimationTime(
                candidate, duration, AnimationLoopMode::Loop);
            return true;
        }
        const float32 dir = direction >= 0.0f ? 1.0f : -1.0f;
        const float32 period = duration * 2.0f;
        float32 phase = dir >= 0.0f ? playhead : (period - playhead);
        phase = std::fmod(phase, period);
        if (phase < 0.0f) phase += period;
        phase = std::fmod(phase + deltaSeconds, period);
        if (phase <= duration) {
            playhead = phase;
            direction = 1.0f;
        } else {
            playhead = period - phase;
            direction = -1.0f;
        }
        return true;
    }

    /// Advances a playhead constrained to the sub-range
    /// [rangeStart, rangeEnd] of a timeline. Internally offsets by rangeStart
    /// and advances within rangeEnd - rangeStart using @p loopMode, preserving
    /// Once (clamps to rangeEnd, sets reachedEnd) / Loop (wraps inside range)
    /// / PingPong (reflects at both range bounds and updates direction).
    /// Rejects non-finite values, deltaSeconds <= 0, rangeStart < 0,
    /// rangeEnd <= rangeStart or a playhead outside the range, leaving all
    /// outputs untouched.
    inline bool AdvanceEditorAnimationPlayheadInRange(
        float32& playhead, float32& direction, float32 deltaSeconds,
        float32 rangeStart, float32 rangeEnd, AnimationLoopMode loopMode,
        bool& reachedEnd) {
        if (!std::isfinite(playhead) || !std::isfinite(direction) ||
            !std::isfinite(deltaSeconds) || deltaSeconds <= 0.0f ||
            !std::isfinite(rangeStart) || !std::isfinite(rangeEnd) ||
            rangeStart < 0.0f || rangeEnd <= rangeStart ||
            playhead < rangeStart || playhead > rangeEnd)
            return false;
        const float32 rangeDuration = rangeEnd - rangeStart;
        if (!std::isfinite(rangeDuration) || rangeDuration <= 0.0f)
            return false;
        float32 relative = playhead - rangeStart;
        float32 localDirection = direction;
        bool localReachedEnd = false;
        if (!AdvanceEditorAnimationPlayhead(relative, localDirection,
                                            deltaSeconds, rangeDuration,
                                            loopMode, localReachedEnd))
            return false;
        const float32 next = rangeStart + relative;
        if (!std::isfinite(next)) return false;
        playhead = next;
        direction = localDirection;
        reachedEnd = localReachedEnd;
        return true;
    }

    inline float32 InterpolateScalar(float32 t, float32 a, float32 b,
                                    AnimationInterpolation mode,
                                    float32 outTangentA = 0.0f,
                                    float32 inTangentB = 0.0f) {
        if (mode == AnimationInterpolation::Step) return a;
        if (mode == AnimationInterpolation::Smooth) {
            const float32 h = t * t * (3.0f - 2.0f * t);
            const float32 m0 = outTangentA;
            const float32 m1 = inTangentB;
            return a + (b - a) * h + (m0 * (t - 1.0f) + m1 * t) *
                                         t * (t - 1.0f);
        }
        return a + (b - a) * t;
    }

    inline bool SampleEditorAnimationTrack(const EditorAnimationTrack& track,
                                          float32 time,
                                          std::array<float32, 4>& out) {
        out = {0, 0, 0, 1};
        if (track.keyframes.empty()) return false;
        const uint8 dim = track.Dimension();
        if (time <= track.keyframes.front().time) {
            out = track.keyframes.front().value;
            return true;
        }
        if (time >= track.keyframes.back().time) {
            out = track.keyframes.back().value;
            return true;
        }
        size_t prev = 0;
        size_t next = track.keyframes.size() - 1;
        for (size_t i = 0; i + 1 < track.keyframes.size(); ++i) {
            if (track.keyframes[i].time <= time &&
                track.keyframes[i + 1].time >= time) {
                prev = i;
                next = i + 1;
                break;
            }
        }
        const float32 t0 = track.keyframes[prev].time;
        const float32 t1 = track.keyframes[next].time;
        float32 alpha = 0.0f;
        if (t1 > t0) alpha = (time - t0) / (t1 - t0);
        if (!std::isfinite(alpha)) alpha = 0.0f;
        alpha = std::clamp(alpha, 0.0f, 1.0f);
        for (uint8 d = 0; d < dim; ++d) {
            out[d] = InterpolateScalar(
                alpha, track.keyframes[prev].value[d],
                track.keyframes[next].value[d], track.interpolation,
                track.keyframes[prev].outTangent[d],
                track.keyframes[next].inTangent[d]);
        }
        for (uint8 d = dim; d < 4; ++d) out[d] = track.keyframes[prev].value[d];
        return true;
    }

    inline bool SampleEditorAnimationTrack(const EditorAnimationTrack& track,
                                          float32 time, float32& out) {
        std::array<float32, 4> values{};
        if (!SampleEditorAnimationTrack(track, time, values)) return false;
        out = values[0];
        return true;
    }

} // namespace Animation
} // namespace Engine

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

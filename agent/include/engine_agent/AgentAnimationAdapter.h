#pragma once

/**
 * @file AgentAnimationAdapter.h
 * @brief Animation timeline agent adapter (AI-4 / 9.456).
 *
 * Wraps the existing pure EditorAnimationTimeline / Sampling / PoseSampler /
 * Retiming helpers with fail-closed, validation-backed agent operations:
 *   - track/keyframe authoring with stable ids and sorted keys
 *   - deterministic wrapped track sampling and multi-track pose sampling
 *   - weighted layered pose blending
 *   - rollback-safe retime, key reduction and quantization
 * Every mutating operation works on a validated copy and commits only when
 * the result is a valid timeline; failures leave the timeline untouched.
 */

#include "Engine/Editor/Animation/EditorAnimationPoseSampler.h"
#include "Engine/Editor/Animation/EditorAnimationRetiming.h"
#include "Engine/Editor/Animation/EditorAnimationSampling.h"
#include "Engine/Editor/Animation/EditorAnimationTimeline.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace engine_agent {

using Engine::AnimationLoopMode;
using Engine::AnimationInterpolation;
using Engine::AnimationPropertyType;
using Engine::Animation::EditorAnimationKeyframe;
using Engine::Animation::EditorAnimationPose;
using Engine::Animation::EditorAnimationPoseLayer;
using Engine::Animation::EditorAnimationTimeline;
using Engine::Animation::EditorAnimationTrack;

class AgentAnimationAdapter {
public:
    AgentAnimationAdapter() = default;

    bool SetTimeline(const EditorAnimationTimeline& timeline) {
        if (!Engine::Animation::ValidateEditorAnimationTimeline(timeline))
            return false;
        m_Timeline = timeline;
        return true;
    }

    const EditorAnimationTimeline& Timeline() const { return m_Timeline; }
    bool IsValid() const {
        return Engine::Animation::ValidateEditorAnimationTimeline(m_Timeline);
    }

    uint32 AddTrack(const std::string& name, AnimationPropertyType type) {
        if (name.empty() ||
            static_cast<uint8>(type) >
                static_cast<uint8>(AnimationPropertyType::Vec4)) {
            return 0;
        }
        EditorAnimationTimeline backup = m_Timeline;
        const uint32 id =
            Engine::Animation::AddEditorAnimationTrack(m_Timeline, name, type);
        if (id == 0 ||
            !Engine::Animation::ValidateEditorAnimationTimeline(m_Timeline)) {
            m_Timeline = std::move(backup);
            return 0;
        }
        return id;
    }

    bool RemoveTrack(uint32 trackId) {
        EditorAnimationTimeline backup = m_Timeline;
        if (!Engine::Animation::RemoveEditorAnimationTrack(m_Timeline,
                                                           trackId) ||
            !Engine::Animation::ValidateEditorAnimationTimeline(m_Timeline)) {
            m_Timeline = std::move(backup);
            return false;
        }
        return true;
    }

    bool SetTrackTarget(uint32 trackId, const std::string& targetPath,
                        const std::string& property) {
        EditorAnimationTrack* track =
            Engine::Animation::FindEditorAnimationTrack(m_Timeline, trackId);
        if (!track || property.empty()) return false;
        EditorAnimationTimeline backup = m_Timeline;
        track->targetPath = targetPath;
        track->property = property;
        if (!Engine::Animation::ValidateEditorAnimationTimeline(m_Timeline)) {
            m_Timeline = std::move(backup);
            return false;
        }
        return true;
    }

    bool SetTrackInterpolation(uint32 trackId, AnimationInterpolation mode) {
        if (static_cast<uint8>(mode) > static_cast<uint8>(AnimationInterpolation::Smooth))
            return false;
        EditorAnimationTrack* track =
            Engine::Animation::FindEditorAnimationTrack(m_Timeline, trackId);
        if (!track) return false;
        EditorAnimationTimeline backup = m_Timeline;
        track->interpolation = mode;
        if (!Engine::Animation::ValidateEditorAnimationTimeline(m_Timeline)) {
            m_Timeline = std::move(backup);
            return false;
        }
        return true;
    }

    uint32 AddKeyframe(uint32 trackId, float32 time,
                       const std::array<float32, 4>& values) {
        if (!std::isfinite(time) || time < 0.0f) return 0;
        EditorAnimationTrack* track =
            Engine::Animation::FindEditorAnimationTrack(m_Timeline, trackId);
        if (!track) return 0;
        const uint8 dimension = track->Dimension();
        for (uint8 i = 0; i < dimension; ++i) {
            if (!std::isfinite(values[i])) return 0;
        }
        if (m_Timeline.nextKeyframeId == 0) return 0;
        EditorAnimationTimeline backup = m_Timeline;
        uint32 id = m_Timeline.nextKeyframeId;
        // Keep ids unique even when a caller-supplied timeline has stale
        // counters; bounded by the existing keyframe count.
        size_t attempts = 0;
        const size_t maxAttempts = CountKeyframes(m_Timeline) + 1;
        while (KeyframeIdExists(m_Timeline, id)) {
            if (++attempts > maxAttempts ||
                id == std::numeric_limits<uint32>::max()) {
                m_Timeline = std::move(backup);
                return 0;
            }
            ++id;
        }
        if (id == std::numeric_limits<uint32>::max()) {
            m_Timeline = std::move(backup);
            return 0;
        }
        EditorAnimationKeyframe key;
        key.id = id;
        key.time = time;
        key.value = values;
        key.dimension = dimension;
        if (!key.IsValid()) {
            m_Timeline = std::move(backup);
            return 0;
        }
        track = Engine::Animation::FindEditorAnimationTrack(m_Timeline, trackId);
        track->keyframes.push_back(key);
        Engine::Animation::SortEditorAnimationTrackKeyframes(*track);
        m_Timeline.nextKeyframeId = id + 1;
        Engine::Animation::RecalculateEditorAnimationDuration(m_Timeline);
        if (!Engine::Animation::ValidateEditorAnimationTimeline(m_Timeline)) {
            m_Timeline = std::move(backup);
            return 0;
        }
        return id;
    }

    bool RemoveKeyframe(uint32 trackId, uint32 keyframeId) {
        EditorAnimationTrack* track =
            Engine::Animation::FindEditorAnimationTrack(m_Timeline, trackId);
        if (!track) return false;
        for (size_t i = 0; i < track->keyframes.size(); ++i) {
            if (track->keyframes[i].id == keyframeId) {
                track->keyframes.erase(track->keyframes.begin() +
                                       static_cast<std::ptrdiff_t>(i));
                return Engine::Animation::ValidateEditorAnimationTimeline(
                    m_Timeline);
            }
        }
        return false;
    }

    bool SampleTrack(uint32 trackId, float32 time,
                     std::array<float32, 4>& outValues) const {
        if (!std::isfinite(time) || !IsValid()) return false;
        const EditorAnimationTrack* track =
            Engine::Animation::FindEditorAnimationTrack(m_Timeline, trackId);
        if (!track) return false;
        const float32 wrapped = WrapTime(time);
        std::array<float32, 4> temp{};
        if (!Engine::Animation::SampleEditorAnimationTrack(*track, wrapped,
                                                           temp)) {
            return false;
        }
        outValues = temp;
        return true;
    }

    bool SamplePose(const std::string& targetPath, float32 time,
                    EditorAnimationPose& outPose) const {
        if (!std::isfinite(time) || !IsValid()) return false;
        EditorAnimationPose temp{};
        if (!Engine::Animation::SampleEditorAnimationPose(
                m_Timeline, targetPath, time, temp)) {
            return false;
        }
        outPose = temp;
        return true;
    }

    static bool BlendPoses(const std::vector<EditorAnimationPoseLayer>& layers,
                           float32 time, EditorAnimationPose& outPose) {
        if (!std::isfinite(time) || layers.empty()) return false;
        for (const EditorAnimationPoseLayer& layer : layers) {
            if (!std::isfinite(layer.weight) || layer.weight < 0.0f)
                return false;
            if (layer.timeline &&
                !Engine::Animation::ValidateEditorAnimationTimeline(
                    *layer.timeline)) {
                return false;
            }
        }
        EditorAnimationPose temp{};
        if (!Engine::Animation::BlendEditorAnimationPoseLayers(layers, time,
                                                                temp)) {
            return false;
        }
        outPose = temp;
        return true;
    }

    bool Retime(float32 scale, float32 offset) {
        if (!std::isfinite(scale) || scale <= 0.0f ||
            !std::isfinite(offset)) {
            return false;
        }
        EditorAnimationTimeline working = m_Timeline;
        if (!Engine::Animation::RetimingEditorAnimationTimeline(
                working, scale, offset)) {
            return false;
        }
        const float32 newDuration =
            m_Timeline.duration * scale + offset;
        if (!std::isfinite(newDuration) || newDuration < 0.0f) return false;
        for (const auto& marker : working.markers) {
            if (marker.time < 0.0f) return false;
        }
        for (const auto& event : working.events) {
            if (event.time < 0.0f) return false;
        }
        for (const auto& range : working.ranges) {
            if (range.startTime < 0.0f || range.endTime < 0.0f) return false;
        }
        working.duration = newDuration;
        if (!Engine::Animation::ValidateEditorAnimationTimeline(working))
            return false;
        m_Timeline = std::move(working);
        return true;
    }

    bool ReduceTrackKeys(uint32 trackId, float32 tolerance,
                         size_t* outRemainingKeys = nullptr) {
        if (!std::isfinite(tolerance) || tolerance < 0.0f) return false;
        EditorAnimationTrack* track =
            Engine::Animation::FindEditorAnimationTrack(m_Timeline, trackId);
        if (!track || track->keyframes.size() < 2) return false;
        EditorAnimationTimeline backup = m_Timeline;
        track = Engine::Animation::FindEditorAnimationTrack(m_Timeline, trackId);
        if (!Engine::Animation::ReduceEditorAnimationTrack(*track, tolerance) ||
            !Engine::Animation::ValidateEditorAnimationTimeline(m_Timeline)) {
            m_Timeline = std::move(backup);
            return false;
        }
        if (outRemainingKeys) {
            const EditorAnimationTrack* result =
                Engine::Animation::FindEditorAnimationTrack(m_Timeline,
                                                            trackId);
            *outRemainingKeys =
                result ? result->keyframes.size() : static_cast<size_t>(0);
        }
        return true;
    }

    bool QuantizeTrack(uint32 trackId, float32 step) {
        if (!std::isfinite(step) || step <= 0.0f) return false;
        EditorAnimationTimeline backup = m_Timeline;
        EditorAnimationTrack* track =
            Engine::Animation::FindEditorAnimationTrack(m_Timeline, trackId);
        if (!track) return false;
        if (!Engine::Animation::QuantizeEditorAnimationTrack(*track, step) ||
            !Engine::Animation::ValidateEditorAnimationTimeline(m_Timeline)) {
            m_Timeline = std::move(backup);
            return false;
        }
        return true;
    }

    bool SetLoopMode(AnimationLoopMode mode) {
        if (static_cast<uint8>(mode) >
            static_cast<uint8>(AnimationLoopMode::PingPong)) {
            return false;
        }
        m_Timeline.loopMode = mode;
        return true;
    }

private:
    float32 WrapTime(float32 time) const {
        if (m_Timeline.duration <= 0.0f) return 0.0f;
        return Engine::Animation::WrapEditorAnimationTime(
            time, m_Timeline.duration, m_Timeline.loopMode);
    }

    static bool KeyframeIdExists(const EditorAnimationTimeline& timeline,
                                 uint32 id) {
        for (const EditorAnimationTrack& track : timeline.tracks) {
            for (const EditorAnimationKeyframe& key : track.keyframes) {
                if (key.id == id) return true;
            }
        }
        return false;
    }

    static size_t CountKeyframes(const EditorAnimationTimeline& timeline) {
        size_t count = 0;
        for (const EditorAnimationTrack& track : timeline.tracks)
            count += track.keyframes.size();
        return count;
    }

    EditorAnimationTimeline m_Timeline;
};

}  // namespace engine_agent

#pragma once

/**
 * @file EditorAnimationPoseSampler.h
 * @brief Multi-track and layered pose sampling helpers (9.425).
 */

#include "Engine/Editor/Animation/EditorAnimationTimeline.h"
#include "Engine/Editor/Animation/EditorAnimationSampling.h"
#include "Engine/Core/RHI/MathTypes.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace Engine {
namespace Animation {

    struct EditorAnimationPose {
        Vec3 position{0.0f, 0.0f, 0.0f};
        Vec3 rotation{0.0f, 0.0f, 0.0f};
        Vec3 scale{1.0f, 1.0f, 1.0f};
        bool hasPosition = false;
        bool hasRotation = false;
        bool hasScale = false;
    };

    inline bool SampleEditorAnimationPose(const EditorAnimationTimeline& timeline,
                                          const std::string& targetPath,
                                          float32 time,
                                          EditorAnimationPose& outPose) {
        outPose = EditorAnimationPose{};
        bool any = false;
        const float32 wrappedTime = WrapEditorAnimationTime(
            time, timeline.duration, timeline.loopMode);
        // Solo: when at least one track is soloed only solo tracks play.
        const bool anySolo = std::any_of(
            timeline.tracks.begin(), timeline.tracks.end(),
            [](const EditorAnimationTrack& track) { return track.solo; });
        for (const EditorAnimationTrack& track : timeline.tracks) {
            if (track.muted) continue;
            if (anySolo && !track.solo) continue;
            if (!targetPath.empty() && track.targetPath != targetPath) continue;
            std::array<float32, 4> values{};
            if (!SampleEditorAnimationTrack(track, wrappedTime, values))
                continue;
            const std::string& property = track.property.empty()
                                            ? track.name
                                            : track.property;
            if (property == "position" || property == "Position") {
                outPose.position = Vec3(values[0], values[1], values[2]);
                outPose.hasPosition = true;
                any = true;
            } else if (property == "rotation" || property == "Rotation") {
                outPose.rotation = Vec3(values[0], values[1], values[2]);
                outPose.hasRotation = true;
                any = true;
            } else if (property == "scale" || property == "Scale") {
                outPose.scale = Vec3(values[0], values[1], values[2]);
                outPose.hasScale = true;
                any = true;
            }
        }
        return any;
    }

    struct EditorAnimationPoseLayer {
        const EditorAnimationTimeline* timeline = nullptr;
        std::string targetPath;
        float32 weight = 1.0f;
        bool muted = false;
    };

    inline bool BlendEditorAnimationPoseLayers(
        const std::vector<EditorAnimationPoseLayer>& layers, float32 time,
        EditorAnimationPose& outPose) {
        outPose = EditorAnimationPose{};
        bool hasBase = false;
        EditorAnimationPose base{};
        float32 totalWeight = 0.0f;
        for (const EditorAnimationPoseLayer& layer : layers) {
            if (layer.muted || !layer.timeline || layer.weight <= 0.0f) continue;
            EditorAnimationPose sampled{};
            if (!SampleEditorAnimationPose(*layer.timeline, layer.targetPath,
                                           time, sampled))
                continue;
            if (!hasBase) {
                base = sampled;
                outPose = sampled;
                hasBase = true;
                totalWeight = layer.weight;
                continue;
            }
            const float32 w = layer.weight / (totalWeight + layer.weight);
            if (sampled.hasPosition && outPose.hasPosition) {
                outPose.position.x += (sampled.position.x - outPose.position.x) * w;
                outPose.position.y += (sampled.position.y - outPose.position.y) * w;
                outPose.position.z += (sampled.position.z - outPose.position.z) * w;
            } else if (sampled.hasPosition) {
                outPose.position = sampled.position;
                outPose.hasPosition = true;
            }
            if (sampled.hasRotation && outPose.hasRotation) {
                outPose.rotation.x += (sampled.rotation.x - outPose.rotation.x) * w;
                outPose.rotation.y += (sampled.rotation.y - outPose.rotation.y) * w;
                outPose.rotation.z += (sampled.rotation.z - outPose.rotation.z) * w;
            } else if (sampled.hasRotation) {
                outPose.rotation = sampled.rotation;
                outPose.hasRotation = true;
            }
            if (sampled.hasScale && outPose.hasScale) {
                outPose.scale.x += (sampled.scale.x - outPose.scale.x) * w;
                outPose.scale.y += (sampled.scale.y - outPose.scale.y) * w;
                outPose.scale.z += (sampled.scale.z - outPose.scale.z) * w;
            } else if (sampled.hasScale) {
                outPose.scale = sampled.scale;
                outPose.hasScale = true;
            }
            totalWeight += layer.weight;
        }
        if (!hasBase) {
            outPose.scale = Vec3(1, 1, 1);
            return false;
        }
        return true;
    }

} // namespace Animation
} // namespace Engine

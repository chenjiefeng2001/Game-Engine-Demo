#pragma once

/**
 * @file VelocityHistory.h
 * @brief Per-entity previous-model cache for the velocity pass (9.310)
 *
 * Pure logic (no GL) so the lifecycle rules are unit-testable:
 *   - first frame an entity is seen -> prev = curr (zero velocity);
 *   - an entity missing for at least one frame -> prev = curr on return
 *     (hidden -> visible must not streak from the old pose);
 *   - entity IDs are the scene entity IDs (stable across frames);
 *   - entries not seen in the last frame are pruned (bounded memory).
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"

#include <unordered_map>
#include <vector>

namespace Engine {
namespace RHI {

/// Wave 2 contract (9.362): inputs consumed by the velocity pass. The rigid
/// branch is live today (current/previous model matrices); the skinning and
/// morph slots are reserved for Wave 3 authoring-fidelity work so adding
/// skinned/vertex-animated velocity requires no interface rewrite.
struct MotionVectorInput {
    Mat4 currModel;
    Mat4 prevModel;
    /// Optional previous-frame bone palette (empty for rigid entities).
    std::vector<Mat4> prevBoneMatrices;
    /// Optional previous-frame morph weights (empty for rigid entities).
    std::vector<float> prevMorphWeights;

    bool HasSkinning() const noexcept { return !prevBoneMatrices.empty(); }
    bool HasMorphs() const noexcept { return !prevMorphWeights.empty(); }
    bool IsRigid() const noexcept { return !HasSkinning() && !HasMorphs(); }
};

class VelocityHistory {
public:
    /// Marks a frame boundary; call once per velocity pass.
    void BeginFrame() { ++m_Frame; }

    /// Previous model matrix for the entity, updating the cache with
    /// the current one. Returns the current matrix on the first frame
    /// the entity is seen (or after any gap), i.e. zero velocity.
    Mat4 PrevModelFor(uint64 entityId, const Mat4& currentModel) {
        return PrevMotionFor(entityId, currentModel).prevModel;
    }

    /// Wave 2: rigid plus reserved skinning/morph motion input. Previous bone
    /// palettes / morph weights are returned only for consecutive frames and
    /// only when the caller supplies current ones (otherwise they stay empty,
    /// preserving the rigid path).
    MotionVectorInput PrevMotionFor(
        uint64 entityId, const Mat4& currentModel,
        const std::vector<Mat4>* currentBoneMatrices = nullptr,
        const std::vector<float>* currentMorphWeights = nullptr) {
        auto it = m_Entries.find(entityId);
        const bool consecutive =
            it != m_Entries.end() && it->second.lastSeenFrame + 1 == m_Frame;
        MotionVectorInput input;
        input.currModel = currentModel;
        input.prevModel = currentModel;
        if (consecutive) {
            input.prevModel = it->second.model;
            if (currentBoneMatrices && !it->second.boneMatrices.empty())
                input.prevBoneMatrices = it->second.boneMatrices;
            if (currentMorphWeights && !it->second.morphWeights.empty())
                input.prevMorphWeights = it->second.morphWeights;
        }
        Entry& entry = m_Entries[entityId];
        entry.model = currentModel;
        entry.lastSeenFrame = m_Frame;
        entry.boneMatrices =
            currentBoneMatrices ? *currentBoneMatrices : std::vector<Mat4>{};
        entry.morphWeights =
            currentMorphWeights ? *currentMorphWeights : std::vector<float>{};
        return input;
    }

    /// Drops entities that were not drawn this frame.
    void EndFrame() {
        for (auto it = m_Entries.begin(); it != m_Entries.end();) {
            if (it->second.lastSeenFrame != m_Frame) {
                it = m_Entries.erase(it);
            } else {
                ++it;
            }
        }
    }

    void Reset() {
        m_Entries.clear();
        m_Frame = 0;
    }

    size_t TrackedCount() const noexcept { return m_Entries.size(); }
    uint64 FrameIndex() const noexcept { return m_Frame; }

private:
    struct Entry {
        Mat4 model;
        uint64 lastSeenFrame = 0;
        std::vector<Mat4> boneMatrices;
        std::vector<float> morphWeights;
    };
    std::unordered_map<uint64, Entry> m_Entries;
    uint64 m_Frame = 0;
};

} // namespace RHI
} // namespace Engine

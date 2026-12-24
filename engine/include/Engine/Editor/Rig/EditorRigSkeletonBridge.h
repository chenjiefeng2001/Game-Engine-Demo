#pragma once

/**
 * @file EditorRigSkeletonBridge.h
 * @brief Converts editor rig hierarchy/pose into the runtime Skeleton (9.474).
 */

#include "Engine/Editor/Rig/EditorRigPose.h"
#include "Engine/Animation/Skeleton.h"

#include <functional>
#include <vector>

namespace Engine {
namespace Rig {

    /// Builds a runtime Skeleton from an editor rig: bones are added in
    /// parent-before-child order with bind-world matrices (inverse bind
    /// verified non-singular) and local pose matrices composed from each
    /// bone's localPose TRS, then UpdateWorldPoses computes current pose and
    /// skinning matrices. Rejects invalid/empty rigs, singular binds or
    /// duplicate/invalid hierarchy without touching @p outSkeleton.
    inline bool BuildEngineSkeletonFromRig(const EditorRigHierarchy& rig,
                                           Skeleton& outSkeleton) {
        if (rig.bones.empty() || !rig.IsValid()) return false;
        std::vector<Mat4> bindWorld;
        if (!ComputeRigBindWorldMatrices(rig, bindWorld) ||
            bindWorld.size() != rig.bones.size())
            return false;
        for (const Mat4& matrix : bindWorld) {
            Mat4 inverse;
            if (!RigPoseDetail::Invert(matrix, inverse)) return false;
        }
        Skeleton skeleton;
        std::function<bool(int32, int32)> addBone =
            [&](int32 oldIndex, int32 newParentIndex) -> bool {
            if (oldIndex < 0 ||
                oldIndex >= static_cast<int32>(rig.bones.size()))
                return false;
            const EditorRigBone& source =
                rig.bones[static_cast<size_t>(oldIndex)];
            Bone bone(source.name, newParentIndex,
                      bindWorld[static_cast<size_t>(oldIndex)]);
            const Mat4 local = RigPoseDetail::ComposeTransform(source.localPose);
            for (float value : local.data) {
                if (!std::isfinite(value)) return false;
            }
            bone.localPoseMatrix = local;
            const int32 newIndex = skeleton.AddBone(bone);
            if (newIndex < 0) return false;
            for (int32 child : GetRigChildren(rig, oldIndex)) {
                if (!addBone(child, newIndex)) return false;
            }
            return true;
        };
        for (size_t i = 0; i < rig.bones.size(); ++i) {
            if (rig.bones[i].parentIndex == -1) {
                if (!addBone(static_cast<int32>(i), -1)) return false;
            }
        }
        if (skeleton.GetBoneCount() != rig.bones.size()) return false;
        skeleton.UpdateWorldPoses();
        if (skeleton.GetSkinningMatrices().size() != rig.bones.size())
            return false;
        outSkeleton = std::move(skeleton);
        return true;
    }

} // namespace Rig
} // namespace Engine

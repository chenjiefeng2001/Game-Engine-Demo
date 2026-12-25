#pragma once

/**
 * @file EditorRigHierarchy.h
 * @brief Pure rig hierarchy model (9.427).
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Engine {
namespace Rig {

    struct EditorRigTransform {
        Vec3 translation{0.0f, 0.0f, 0.0f};
        Vec3 rotation{0.0f, 0.0f, 0.0f}; // Euler degrees or radians; treated as radians by helpers
        Vec3 scale{1.0f, 1.0f, 1.0f};

        bool IsValid() const {
            return std::isfinite(translation.x) && std::isfinite(translation.y) &&
                   std::isfinite(translation.z) &&
                   std::isfinite(rotation.x) && std::isfinite(rotation.y) &&
                   std::isfinite(rotation.z) && std::isfinite(scale.x) &&
                   std::isfinite(scale.y) && std::isfinite(scale.z) &&
                   scale.x != 0.0f && scale.y != 0.0f && scale.z != 0.0f;
        }
    };

    struct EditorRigBone {
        uint32 id = 0;
        std::string name;
        int32 parentIndex = -1;
        EditorRigTransform bindLocal;
        EditorRigTransform localPose;
        bool enabled = true;

        bool IsValid() const {
            return id != 0 && !name.empty() && bindLocal.IsValid() &&
                   localPose.IsValid();
        }
    };

    struct EditorRigHierarchy {
        std::string name = "Rig";
        std::vector<EditorRigBone> bones;
        uint32 nextBoneId = 1;

        bool IsValid() const {
            if (name.empty()) return false;
            std::vector<std::string> names;
            for (const EditorRigBone& bone : bones) {
                if (!bone.IsValid()) return false;
                if (bone.parentIndex < -1 ||
                    bone.parentIndex >= static_cast<int32>(bones.size()))
                    return false;
                names.push_back(bone.name);
            }
            std::vector<std::string> sorted = names;
            std::sort(sorted.begin(), sorted.end());
            if (std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end())
                return false;
            // cycle check
            for (size_t i = 0; i < bones.size(); ++i) {
                int32 current = static_cast<int32>(i);
                std::vector<int32> seen;
                while (current != -1) {
                    if (std::find(seen.begin(), seen.end(), current) !=
                        seen.end())
                        return false;
                    seen.push_back(current);
                    if (current < 0 || current >= static_cast<int32>(bones.size()))
                        return false;
                    current = bones[current].parentIndex;
                }
            }
            return true;
        }
    };

    inline EditorRigBone* FindRigBone(EditorRigHierarchy& rig, uint32 id) {
        for (EditorRigBone& bone : rig.bones)
            if (bone.id == id) return &bone;
        return nullptr;
    }
    inline const EditorRigBone* FindRigBone(const EditorRigHierarchy& rig,
                                            uint32 id) {
        for (const EditorRigBone& bone : rig.bones)
            if (bone.id == id) return &bone;
        return nullptr;
    }
    inline int32 FindRigBoneIndex(const EditorRigHierarchy& rig, uint32 id) {
        for (size_t i = 0; i < rig.bones.size(); ++i)
            if (rig.bones[i].id == id) return static_cast<int32>(i);
        return -1;
    }
    inline std::vector<int32> GetRigChildren(const EditorRigHierarchy& rig,
                                             int32 parentIndex) {
        std::vector<int32> children;
        for (size_t i = 0; i < rig.bones.size(); ++i) {
            if (rig.bones[i].parentIndex == parentIndex)
                children.push_back(static_cast<int32>(i));
        }
        return children;
    }
    inline uint32 AddRigBone(EditorRigHierarchy& rig, const std::string& name,
                             int32 parentIndex,
                             const EditorRigTransform& bindLocal) {
        if (name.empty() || !bindLocal.IsValid() || rig.nextBoneId == 0)
            return 0;
        if (parentIndex < -1 || parentIndex >= static_cast<int32>(rig.bones.size()))
            return 0;
        EditorRigBone bone;
        bone.id = rig.nextBoneId++;
        bone.name = name;
        bone.parentIndex = parentIndex;
        bone.bindLocal = bindLocal;
        bone.localPose = bindLocal;
        rig.bones.push_back(bone);
        if (!rig.IsValid()) {
            rig.bones.pop_back();
            --rig.nextBoneId;
            return 0;
        }
        return bone.id;
    }
    inline bool SetRigParent(EditorRigHierarchy& rig, uint32 boneId,
                             int32 newParentIndex) {
        const int32 index = FindRigBoneIndex(rig, boneId);
        if (index < 0) return false;
        if (newParentIndex < -1 ||
            newParentIndex >= static_cast<int32>(rig.bones.size()))
            return false;
        if (newParentIndex == index) return false;
        // cycle check
        int32 current = newParentIndex;
        while (current != -1) {
            if (current == index) return false;
            current = rig.bones[current].parentIndex;
        }
        EditorRigHierarchy before = rig;
        rig.bones[index].parentIndex = newParentIndex;
        if (!rig.IsValid()) {
            rig = before;
            return false;
        }
        return true;
    }
    /// Renames a bone. Rejects empty names, duplicate names, unknown ids
    /// and no-op renames; the hierarchy is restored on validation failure.
    inline bool RenameRigBone(EditorRigHierarchy& rig, uint32 boneId,
                               const std::string& name) {
        if (name.empty()) return false;
        for (const EditorRigBone& bone : rig.bones)
            if (bone.name == name && bone.id != boneId) return false;
        EditorRigBone* bone = FindRigBone(rig, boneId);
        if (!bone || bone->name == name) return false;
        const std::string before = bone->name;
        bone->name = name;
        if (!rig.IsValid()) {
            bone->name = before;
            return false;
        }
        return true;
    }

    inline bool RemoveRigBone(EditorRigHierarchy& rig, uint32 boneId) {
        const int32 index = FindRigBoneIndex(rig, boneId);
        if (index < 0) return false;
        // remove descendants first
        std::vector<int32> toRemove;
        std::vector<int32> stack;
        stack.push_back(index);
        while (!stack.empty()) {
            const int32 current = stack.back();
            stack.pop_back();
            toRemove.push_back(current);
            for (int32 child : GetRigChildren(rig, current))
                stack.push_back(child);
        }
        std::sort(toRemove.rbegin(), toRemove.rend());
        for (int32 idx : toRemove) {
            rig.bones.erase(rig.bones.begin() + idx);
        }
        // fix parent indices
        for (EditorRigBone& bone : rig.bones) {
            if (bone.parentIndex < 0) continue;
            int32 removedBefore = 0;
            for (int32 idx : toRemove) {
                if (idx < bone.parentIndex) ++removedBefore;
            }
            bone.parentIndex -= removedBefore;
            // if parent removed, attach to root
            bool parentRemoved = false;
            for (int32 idx : toRemove) {
                if (idx == bone.parentIndex + removedBefore) {
                    parentRemoved = true;
                    break;
                }
            }
            if (parentRemoved) bone.parentIndex = -1;
        }
        return rig.IsValid() || rig.bones.empty();
    }

    inline void ComputeRigWorldTransforms(
        const EditorRigHierarchy& rig,
        std::vector<EditorRigTransform>& outWorld) {
        outWorld.assign(rig.bones.size(), EditorRigTransform{});
        // simple recursive TRS accumulation (translation add, rotation add, scale multiply)
        std::function<void(int32, const EditorRigTransform&)> visit;
        // avoid function include? use recursive lambda via std::function
        std::function<void(int32, const EditorRigTransform&)> dfs =
            [&](int32 index, const EditorRigTransform& parentWorld) {
                if (index < 0 || index >= static_cast<int32>(rig.bones.size()))
                    return;
                EditorRigTransform world = rig.bones[index].localPose;
                world.translation = parentWorld.translation + world.translation;
                world.rotation = parentWorld.rotation + world.rotation;
                world.scale = Vec3(parentWorld.scale.x * world.scale.x,
                                   parentWorld.scale.y * world.scale.y,
                                   parentWorld.scale.z * world.scale.z);
                outWorld[index] = world;
                for (int32 child : GetRigChildren(rig, index))
                    dfs(child, world);
            };
        for (size_t i = 0; i < rig.bones.size(); ++i) {
            if (rig.bones[i].parentIndex == -1)
                dfs(static_cast<int32>(i), EditorRigTransform{});
        }
    }

} // namespace Rig
} // namespace Engine

/**
 * @file Skeleton.cpp
 * @brief 骨骼层级实现
 */

#include "Engine/Animation/Skeleton.h"
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <cmath>
#include <cstring>

namespace Engine {

    // ============================================================
    // 骨骼构建
    // ============================================================

    int32 Skeleton::AddRootBone(const std::string& name, const Mat4& bindMatrix) {
        // 检查是否已存在同名骨骼
        if (m_NameToIndex.find(name) != m_NameToIndex.end())
            return m_NameToIndex[name];

        int32 index = static_cast<int32>(m_Bones.size());
        m_Bones.emplace_back(name, -1, bindMatrix);
        m_NameToIndex[name] = index;
        m_RootBones.push_back(index);
        return index;
    }

    int32 Skeleton::AddBone(const std::string& name, const std::string& parentName,
                            const Mat4& bindMatrix) {
        // 检查是否已存在同名骨骼
        if (m_NameToIndex.find(name) != m_NameToIndex.end())
            return m_NameToIndex[name];

        auto it = m_NameToIndex.find(parentName);
        if (it == m_NameToIndex.end())
            return -1;  // 父骨骼不存在

        int32 index = static_cast<int32>(m_Bones.size());
        m_Bones.emplace_back(name, it->second, bindMatrix);
        m_NameToIndex[name] = index;
        return index;
    }

    int32 Skeleton::AddBone(const Bone& bone) {
        if (m_NameToIndex.find(bone.name) != m_NameToIndex.end())
            return m_NameToIndex[bone.name];

        int32 index = static_cast<int32>(m_Bones.size());
        m_Bones.push_back(bone);
        m_NameToIndex[bone.name] = index;
        if (bone.parentIndex == -1) {
            m_RootBones.push_back(index);
        }
        return index;
    }

    // ============================================================
    // 查找
    // ============================================================

    int32 Skeleton::FindBoneIndex(const std::string& name) const {
        auto it = m_NameToIndex.find(name);
        return it != m_NameToIndex.end() ? it->second : -1;
    }

    Bone& Skeleton::GetBone(int32 index) {
        return m_Bones[index];
    }

    const Bone& Skeleton::GetBone(int32 index) const {
        return m_Bones[index];
    }

    // ============================================================
    // 姿势更新
    // ============================================================

    void Skeleton::UpdateWorldPoses() {
        // 确保蒙皮矩阵缓存大小与骨骼数量一致
        if (m_SkinningMatrices.size() != m_Bones.size()) {
            m_SkinningMatrices.resize(m_Bones.size());
        }

        // 从每个根骨骼开始递归更新
        for (int32 rootIdx : m_RootBones) {
            Mat4 parentWorld;
            parentWorld.Identity();
            UpdateBoneWorldPose(rootIdx, parentWorld);
        }
    }

    void Skeleton::UpdateBoneWorldPose(int32 boneIndex, const Mat4& parentWorld) {
        if (boneIndex < 0 || boneIndex >= static_cast<int32>(m_Bones.size()))
            return;

        Bone& bone = m_Bones[boneIndex];

        // currentPoseMatrix = parentWorld * localPoseMatrix
        Mat4Multiply(parentWorld, bone.localPoseMatrix, bone.currentPoseMatrix);

        // 计算蒙皮矩阵 = currentPoseMatrix * inverseBindMatrix
        bone.ComputeSkinningMatrix();

        // 更新缓存
        m_SkinningMatrices[boneIndex] = bone.skinningMatrix;

        // 递归更新子骨骼
        for (int32 i = 0; i < static_cast<int32>(m_Bones.size()); ++i) {
            if (m_Bones[i].parentIndex == boneIndex) {
                UpdateBoneWorldPose(i, bone.currentPoseMatrix);
            }
        }
    }

    void Skeleton::ResetToBindPose() {
        // Bind convention (as used by the loader/sandbox callers):
        // Bone::bindMatrix IS the bind world matrix, and
        // inverseBindMatrix = inverse(bindMatrix). At bind pose
        // currentPoseMatrix must equal bindMatrix so that
        // skinning = bind * inverse(bind) = identity. Therefore the
        // bind local pose is bindMatrix for roots and
        // inverse(parentBind) * bindMatrix for children. The previous
        // identity local pose only produced identity skinning when
        // every bind world matrix was itself identity.
        for (size_t i = 0; i < m_Bones.size(); ++i) {
            Bone& bone = m_Bones[i];
            const glm::mat4 bind =
                glm::make_mat4(bone.bindMatrix.Data());
            glm::mat4 local = bind;
            const int32 parent = bone.parentIndex;
            if (parent >= 0 && parent != static_cast<int32>(i) &&
                parent < static_cast<int32>(m_Bones.size())) {
                const glm::mat4 parentBind =
                    glm::make_mat4(m_Bones[parent].bindMatrix.Data());
                if (std::abs(glm::determinant(parentBind)) > 1e-12f) {
                    local = glm::inverse(parentBind) * bind;
                }
            }
            bool finite = true;
            const float* elems = glm::value_ptr(local);
            for (int k = 0; k < 16; ++k)
                finite = finite && std::isfinite(elems[k]);
            if (finite) {
                std::memcpy(bone.localPoseMatrix.Data(),
                            glm::value_ptr(local), sizeof(float32) * 16);
            } else {
                bone.localPoseMatrix.Identity();
            }
        }
        UpdateWorldPoses();
    }

} // namespace Engine

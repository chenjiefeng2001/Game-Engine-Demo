/**
 * @file AnimationPose.cpp
 * @brief 动画姿势求值器实现
 */

#include "Engine/Animation/AnimationPose.h"
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace Engine {

    // ============================================================
    // 从动画时间线求值
    // ============================================================

namespace {

// Bind-local TRS of a bone: bindMatrix is the bind world matrix, so the
// bind local pose is the same composition ResetToBindPose uses.
void DecomposeBindLocal(const Skeleton& skeleton, int32 boneIndex,
                        Vec3& outPos, Vec3& outEulerDeg, Vec3& outScale) {
    outPos = Vec3(0.0f, 0.0f, 0.0f);
    outEulerDeg = Vec3(0.0f, 0.0f, 0.0f);
    outScale = Vec3(1.0f, 1.0f, 1.0f);
    const Bone& bone = skeleton.GetBone(boneIndex);
    glm::mat4 local = glm::make_mat4(bone.bindMatrix.Data());
    const int32 parent = bone.parentIndex;
    if (parent >= 0 && parent != boneIndex &&
        parent < static_cast<int32>(skeleton.GetBoneCount())) {
        const glm::mat4 parentBind =
            glm::make_mat4(skeleton.GetBone(parent).bindMatrix.Data());
        if (std::abs(glm::determinant(parentBind)) > 1e-12f)
            local = glm::inverse(parentBind) * local;
    }
    outPos = Vec3(local[3].x, local[3].y, local[3].z);
    outScale = Vec3(glm::length(glm::vec3(local[0])),
                    glm::length(glm::vec3(local[1])),
                    glm::length(glm::vec3(local[2])));
    glm::vec3 c0 = local[0];
    glm::vec3 c1 = local[1];
    glm::vec3 c2 = local[2];
    if (glm::determinant(glm::mat3(c0, c1, c2)) < 0.0f) {
        outScale.x = -outScale.x;
        c0 = -c0;
    }
    const auto normalizeOr = [](const glm::vec3& v, float len) {
        return len > 1e-12f ? v / len : glm::vec3(0.0f);
    };
    const glm::mat3 rot(normalizeOr(c0, std::abs(outScale.x)),
                        normalizeOr(c1, std::abs(outScale.y)),
                        normalizeOr(c2, std::abs(outScale.z)));
    // XYZ euler degrees matching ComposeMatrix's R = Rz * Ry * Rx.
    const glm::mat3 m = rot;
    const float sy = std::clamp(-m[0][2], -1.0f, 1.0f);
    const float ry = std::asin(sy);
    float rx = 0.0f;
    float rz = 0.0f;
    if (std::abs(sy) < 0.9999f) {
        rx = std::atan2(m[1][2], m[2][2]);
        rz = std::atan2(m[0][1], m[0][0]);
    } else {
        rz = std::atan2(-m[1][0], m[1][1]);
    }
    constexpr float kRadToDeg = 57.29577951308232f;
    outEulerDeg = Vec3(rx * kRadToDeg, ry * kRadToDeg, rz * kRadToDeg);
}

} // namespace

    void AnimationPose::EvaluateFromTimeline(const AnimationLocalTimeline& timeLine) {
        if (!m_Skeleton) return;

        float32 t = timeLine.GetLocalTime();

        // 扫描所有浮点轨道，解析 "BoneName.property" 命名
        // 我们通过已知的骨骼名称来查找对应的轨道
        for (int32 i = 0; i < static_cast<int32>(m_Skeleton->GetBoneCount()); ++i) {
            const Bone& bone = m_Skeleton->GetBone(i);
            const std::string& boneName = bone.name;

            // 查找 position / rotation / scale 轨道。Tracks carry absolute
            // local TRS, so a missing channel must fall back to the bone's
            // bind-local value — not to zero/identity, which would collapse
            // a rotation-only bone onto its parent's origin.
            bool hasPos = false, hasRot = false, hasScale = false;
            Vec3 pos, rot, scale;
            DecomposeBindLocal(*m_Skeleton, i, pos, rot, scale);

            const AnimationTrack* posTrack = timeLine.GetFloatTrack(boneName + ".position");
            if (posTrack && !posTrack->IsEmpty()) {
                pos = posTrack->EvaluateVec3(t);
                hasPos = true;
            }

            const AnimationTrack* rotTrack = timeLine.GetFloatTrack(boneName + ".rotation");
            if (rotTrack && !rotTrack->IsEmpty()) {
                rot = rotTrack->EvaluateVec3(t);
                hasRot = true;
            }

            const AnimationTrack* scaleTrack = timeLine.GetFloatTrack(boneName + ".scale");
            if (scaleTrack && !scaleTrack->IsEmpty()) {
                scale = scaleTrack->EvaluateVec3(t);
                hasScale = true;
            }

            if (hasPos || hasRot || hasScale) {
                // 从轨道值构建局部变换矩阵
                SetBoneLocalPose(i, pos, rot, scale);
            }
        }
    }

    // ============================================================
    // 设置骨骼局部姿势
    // ============================================================

    void AnimationPose::SetBoneLocalPose(int32 boneIndex,
                                          const Vec3& position,
                                          const Vec3& rotation,
                                          const Vec3& scale) {
        if (!m_Skeleton) return;
        if (boneIndex < 0 || boneIndex >= static_cast<int32>(m_Skeleton->GetBoneCount()))
            return;

        Mat4 localMatrix;
        ComposeMatrix(position, rotation, scale, localMatrix);
        SetBoneLocalMatrix(boneIndex, localMatrix);
    }

    void AnimationPose::SetBoneLocalMatrix(int32 boneIndex, const Mat4& localMatrix) {
        if (!m_Skeleton) return;
        if (boneIndex < 0 || boneIndex >= static_cast<int32>(m_Skeleton->GetBoneCount()))
            return;

        m_Skeleton->GetBone(boneIndex).localPoseMatrix = localMatrix;
    }

    // ============================================================
    // 便捷方法：求值 + 更新世界矩阵
    // ============================================================

    void AnimationPose::EvaluateAndUpdate(const AnimationLocalTimeline& timeLine) {
        EvaluateFromTimeline(timeLine);
        if (m_Skeleton) {
            m_Skeleton->UpdateWorldPoses();
        }
    }

    // ============================================================
    // 组合矩阵：T * R * S
    // ============================================================

    void AnimationPose::ComposeMatrix(const Vec3& pos, const Vec3& rotEuler,
                                      const Vec3& scale, Mat4& out) {
        // 使用 glm 构造
        glm::mat4 trans = glm::translate(glm::mat4(1.0f),
            glm::vec3(pos.x, pos.y, pos.z));

        // 欧拉角（度）转弧度
        // 欧拉角（度）转弧度，使用 XYZ 顺序（先绕 X，再绕 Y，最后绕 Z）
        float rx = glm::radians(rotEuler.x);
        float ry = glm::radians(rotEuler.y);
        float rz = glm::radians(rotEuler.z);

        // 手动构造旋转矩阵: R = Rz * Ry * Rx
        glm::mat4 rotX = glm::rotate(glm::mat4(1.0f), rx, glm::vec3(1, 0, 0));
        glm::mat4 rotY = glm::rotate(glm::mat4(1.0f), ry, glm::vec3(0, 1, 0));
        glm::mat4 rotZ = glm::rotate(glm::mat4(1.0f), rz, glm::vec3(0, 0, 1));
        glm::mat4 rot = rotZ * rotY * rotX;

        glm::mat4 scl = glm::scale(glm::mat4(1.0f),
            glm::vec3(scale.x, scale.y, scale.z));

        glm::mat4 result = trans * rot * scl;

        std::memcpy(out.Data(), glm::value_ptr(result), sizeof(float32) * 16);
    }

} // namespace Engine

#pragma once

/**
 * @file EditorRigPose.h
 * @brief Rig pose/world/skinning matrix evaluation (9.472).
 *
 * Composes EditorRigTransform TRS (radian Euler rotations) into column-major
 * Mat4 locals, evaluates bind and current-pose world hierarchies, computes
 * inverse-bind and skinning matrices and deforms skinned vertices with a
 * linear blend of up to four bone matrices. All functions are fail-closed.
 */

#include "Engine/Editor/Rig/EditorRigHierarchy.h"
#include "Engine/Editor/Rig/EditorSkinWeightDocument.h"

#include <cmath>
#include <cstdint>
#include <functional>
#include <vector>

namespace Engine {
namespace Rig {

    namespace RigPoseDetail {
        inline Mat4 Multiply(const Mat4& a, const Mat4& b) {
            Mat4 out;
            Mat4Multiply(a, b, out);
            return out;
        }

        inline Mat4 ComposeTransform(const EditorRigTransform& transform) {
            const float cx = std::cos(transform.rotation.x);
            const float sx = std::sin(transform.rotation.x);
            const float cy = std::cos(transform.rotation.y);
            const float sy = std::sin(transform.rotation.y);
            const float cz = std::cos(transform.rotation.z);
            const float sz = std::sin(transform.rotation.z);
            // R = Rz * Ry * Rx (row-major 3x3).
            float r[3][3];
            r[0][0] = cz * cy;
            r[0][1] = cz * sy * sx - sz * cx;
            r[0][2] = cz * sy * cx + sz * sx;
            r[1][0] = sz * cy;
            r[1][1] = sz * sy * sx + cz * cx;
            r[1][2] = sz * sy * cx - cz * sx;
            r[2][0] = -sy;
            r[2][1] = cy * sx;
            r[2][2] = cy * cx;
            const float scale[3] = {transform.scale.x, transform.scale.y,
                                    transform.scale.z};
            Mat4 out;
            for (int row = 0; row < 3; ++row) {
                for (int col = 0; col < 3; ++col)
                    out.data[col * 4 + row] = r[row][col] * scale[col];
            }
            out.data[3] = 0.0f;
            out.data[7] = 0.0f;
            out.data[11] = 0.0f;
            out.data[12] = transform.translation.x;
            out.data[13] = transform.translation.y;
            out.data[14] = transform.translation.z;
            out.data[15] = 1.0f;
            return out;
        }

        inline bool Invert(const Mat4& matrix, Mat4& outInverse) {
            double a[4][8];
            for (int row = 0; row < 4; ++row) {
                for (int col = 0; col < 4; ++col) {
                    a[row][col] =
                        static_cast<double>(matrix.data[col * 4 + row]);
                    a[row][col + 4] = (row == col) ? 1.0 : 0.0;
                }
            }
            for (int col = 0; col < 4; ++col) {
                int pivot = col;
                double best = std::fabs(a[col][col]);
                for (int row = col + 1; row < 4; ++row) {
                    const double value = std::fabs(a[row][col]);
                    if (value > best) {
                        best = value;
                        pivot = row;
                    }
                }
                if (!std::isfinite(best) || best <= 1e-12) return false;
                if (pivot != col) {
                    for (int k = 0; k < 8; ++k)
                        std::swap(a[pivot][k], a[col][k]);
                }
                const double invPivot = 1.0 / a[col][col];
                for (int k = 0; k < 8; ++k) a[col][k] *= invPivot;
                for (int row = 0; row < 4; ++row) {
                    if (row == col) continue;
                    const double factor = a[row][col];
                    if (factor == 0.0) continue;
                    for (int k = 0; k < 8; ++k)
                        a[row][k] -= factor * a[col][k];
                }
            }
            Mat4 inverse;
            for (int row = 0; row < 4; ++row) {
                for (int col = 0; col < 4; ++col) {
                    const double value = a[row][col + 4];
                    if (!std::isfinite(value)) return false;
                    inverse.data[col * 4 + row] = static_cast<float>(value);
                }
            }
            outInverse = inverse;
            return true;
        }

        inline bool ComputeWorldRecursive(
            const EditorRigHierarchy& rig,
            const std::function<const EditorRigTransform&(
                const EditorRigBone&)>& pick,
            std::vector<Mat4>& outWorld) {
            outWorld.assign(rig.bones.size(), Mat4{});
            std::vector<bool> visited(rig.bones.size(), false);
            std::function<void(int32, const Mat4&)> visit =
                [&](int32 index, const Mat4& parentWorld) {
                    if (index < 0 ||
                        index >= static_cast<int32>(rig.bones.size()))
                        return;
                    if (visited[static_cast<size_t>(index)]) return;
                    visited[static_cast<size_t>(index)] = true;
                    const EditorRigBone& bone =
                        rig.bones[static_cast<size_t>(index)];
                    const Mat4 local = ComposeTransform(pick(bone));
                    outWorld[static_cast<size_t>(index)] =
                        Multiply(parentWorld, local);
                    for (int32 child : GetRigChildren(rig, index))
                        visit(child, outWorld[static_cast<size_t>(index)]);
                };
            const Mat4 identity;
            for (size_t i = 0; i < rig.bones.size(); ++i) {
                if (rig.bones[i].parentIndex == -1)
                    visit(static_cast<int32>(i), identity);
            }
            for (bool value : visited)
                if (!value) return false;
            return true;
        }
    } // namespace RigPoseDetail

    inline bool ComputeRigBindWorldMatrices(const EditorRigHierarchy& rig,
                                            std::vector<Mat4>& outWorld) {
        if (rig.bones.empty() || !rig.IsValid()) return false;
        std::vector<Mat4> world;
        if (!RigPoseDetail::ComputeWorldRecursive(
                rig,
                [](const EditorRigBone& bone) -> const EditorRigTransform& {
                    return bone.bindLocal;
                },
                world))
            return false;
        outWorld = std::move(world);
        return true;
    }

    /// Evaluates current pose world matrices and skinning matrices
    /// (worldPose * inverse(bindWorld)). Returns false on invalid rig or
    /// singular bind matrices without touching outputs.
    inline bool ComputeRigPoseMatrices(const EditorRigHierarchy& rig,
                                       std::vector<Mat4>& outWorld,
                                       std::vector<Mat4>& outSkinning) {
        if (rig.bones.empty() || !rig.IsValid()) return false;
        std::vector<Mat4> bindWorld;
        if (!ComputeRigBindWorldMatrices(rig, bindWorld)) return false;
        std::vector<Mat4> poseWorld;
        if (!RigPoseDetail::ComputeWorldRecursive(
                rig,
                [](const EditorRigBone& bone) -> const EditorRigTransform& {
                    return bone.localPose;
                },
                poseWorld))
            return false;
        std::vector<Mat4> skinning(bindWorld.size());
        for (size_t i = 0; i < bindWorld.size(); ++i) {
            Mat4 inverseBind;
            if (!RigPoseDetail::Invert(bindWorld[i], inverseBind)) return false;
            skinning[i] =
                RigPoseDetail::Multiply(poseWorld[i], inverseBind);
            for (float value : skinning[i].data) {
                if (!std::isfinite(value)) return false;
            }
        }
        outWorld = std::move(poseWorld);
        outSkinning = std::move(skinning);
        return true;
    }

    /// Transforms bind-pose model-space vertices by the linear blend of
    /// their up-to-four bone skinning matrices. Requires @p skinning to
    /// contain exactly one matrix per bone; returns false on invalid input
    /// without touching @p outPositions.
    inline bool DeformSkinnedPositionsWithMatrices(
        const EditorSkinWeightDocument& doc,
        const std::vector<Mat4>& skinningMatrices,
        std::vector<Vec3>& outPositions) {
        if (!doc.IsValid() || doc.boneCount == 0 ||
            skinningMatrices.size() != doc.boneCount ||
            doc.vertexPositions.size() != doc.weights.size() ||
            doc.vertexPositions.size() != doc.boneIndices.size())
            return false;
        std::vector<Vec3> result(doc.vertexPositions.size(),
                                 Vec3(0.0f, 0.0f, 0.0f));
        for (size_t v = 0; v < doc.vertexPositions.size(); ++v) {
            const Vec3& p = doc.vertexPositions[v];
            Vec3 accumulated(0.0f, 0.0f, 0.0f);
            float totalWeight = 0.0f;
            for (int s = 0; s < 4; ++s) {
                const float weight = doc.weights[v][static_cast<size_t>(s)];
                if (weight <= 0.0f) continue;
                const uint32 bone = doc.boneIndices[v][static_cast<size_t>(s)];
                if (bone >= skinningMatrices.size()) return false;
                const Mat4& matrix = skinningMatrices[bone];
                const Vec4 transformed = Mat4MultiplyVec4(
                    matrix, Vec4(p.x, p.y, p.z, 1.0f));
                if (!std::isfinite(transformed.x) ||
                    !std::isfinite(transformed.y) ||
                    !std::isfinite(transformed.z) ||
                    !std::isfinite(transformed.w))
                    return false;
                const float invW =
                    std::fabs(transformed.w) > 1e-8f ? 1.0f / transformed.w
                                                     : 1.0f;
                accumulated.x += transformed.x * invW * weight;
                accumulated.y += transformed.y * invW * weight;
                accumulated.z += transformed.z * invW * weight;
                totalWeight += weight;
            }
            if (totalWeight > 0.0f) result[v] = accumulated;
            else result[v] = p;
            if (!std::isfinite(result[v].x) || !std::isfinite(result[v].y) ||
                !std::isfinite(result[v].z))
                return false;
        }
        outPositions = std::move(result);
        return true;
    }

    /// Clipboard snapshot of all local pose transforms keyed by bone id.
    struct EditorRigPoseSnapshot {
        bool valid = false;
        std::vector<uint32> boneIds;
        std::vector<EditorRigTransform> localPoses;

        bool IsValid() const {
            if (!valid || boneIds.empty() ||
                boneIds.size() != localPoses.size())
                return false;
            for (size_t i = 0; i < boneIds.size(); ++i) {
                if (!localPoses[i].IsValid()) return false;
                for (size_t j = 0; j < i; ++j)
                    if (boneIds[j] == boneIds[i]) return false;
            }
            return true;
        }
    };

    /// Captures the current local pose transforms of a valid, non-empty rig.
    /// Fail-closed: @p outSnapshot is untouched on failure.
    inline bool CaptureRigPose(const EditorRigHierarchy& rig,
                               EditorRigPoseSnapshot& outSnapshot) {
        if (!rig.IsValid() || rig.bones.empty()) return false;
        EditorRigPoseSnapshot snapshot;
        snapshot.valid = true;
        snapshot.boneIds.reserve(rig.bones.size());
        snapshot.localPoses.reserve(rig.bones.size());
        for (const EditorRigBone& bone : rig.bones) {
            snapshot.boneIds.push_back(bone.id);
            snapshot.localPoses.push_back(bone.localPose);
        }
        if (!snapshot.IsValid()) return false;
        outSnapshot = std::move(snapshot);
        return true;
    }

    /// Applies a pose snapshot to matching bone ids. Every snapshot bone id
    /// must exist in @p rig; @p rig is untouched on failure.
    inline bool ApplyRigPoseSnapshot(EditorRigHierarchy& rig,
                                     const EditorRigPoseSnapshot& snapshot) {
        if (!rig.IsValid() || !snapshot.IsValid()) return false;
        EditorRigHierarchy working = rig;
        for (size_t i = 0; i < snapshot.boneIds.size(); ++i) {
            EditorRigBone* bone =
                FindRigBone(working, snapshot.boneIds[i]);
            if (!bone) return false;
            bone->localPose = snapshot.localPoses[i];
            if (!bone->localPose.IsValid()) return false;
        }
        if (!working.IsValid()) return false;
        rig = std::move(working);
        return true;
    }

    /// Mirrors every bone's local pose across X=0 (YZ plane): translation.x
    /// and Euler rotation y/z are negated, rotation.x and scale unchanged
    /// (reflection conjugation for Rz*Ry*Rx). Rejects invalid/empty rigs
    /// without modifying them.
    inline bool MirrorRigPoseX(EditorRigHierarchy& rig) {
        if (!rig.IsValid() || rig.bones.empty()) return false;
        EditorRigHierarchy working = rig;
        for (EditorRigBone& bone : working.bones) {
            bone.localPose.translation.x = -bone.localPose.translation.x;
            bone.localPose.rotation.y = -bone.localPose.rotation.y;
            bone.localPose.rotation.z = -bone.localPose.rotation.z;
            if (!bone.localPose.IsValid()) return false;
        }
        if (!working.IsValid()) return false;
        rig = std::move(working);
        return true;
    }

    inline bool MirrorRigPoseY(EditorRigHierarchy& rig) {
        if (!rig.IsValid() || rig.bones.empty()) return false;
        EditorRigHierarchy working = rig;
        for (EditorRigBone& bone : working.bones) {
            bone.localPose.translation.y = -bone.localPose.translation.y;
            bone.localPose.rotation.x = -bone.localPose.rotation.x;
            bone.localPose.rotation.z = -bone.localPose.rotation.z;
            if (!bone.localPose.IsValid()) return false;
        }
        if (!working.IsValid()) return false;
        rig = std::move(working);
        return true;
    }

    inline bool MirrorRigPoseZ(EditorRigHierarchy& rig) {
        if (!rig.IsValid() || rig.bones.empty()) return false;
        EditorRigHierarchy working = rig;
        for (EditorRigBone& bone : working.bones) {
            bone.localPose.translation.z = -bone.localPose.translation.z;
            bone.localPose.rotation.x = -bone.localPose.rotation.x;
            bone.localPose.rotation.y = -bone.localPose.rotation.y;
            if (!bone.localPose.IsValid()) return false;
        }
        if (!working.IsValid()) return false;
        rig = std::move(working);
        return true;
    }

} // namespace Rig
} // namespace Engine

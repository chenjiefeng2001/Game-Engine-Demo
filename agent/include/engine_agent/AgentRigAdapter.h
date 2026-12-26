#pragma once

/**
 * @file AgentRigAdapter.h
 * @brief Rig hierarchy, skin weight and pose agent adapter (AI-4 / 9.456).
 *
 * Wraps the existing pure EditorRigHierarchy / EditorSkinWeightDocument /
 * EditorSkinWeightOperations / EditorSkinWeightDiagnostics / EditorRigPose /
 * EditorRigSkeletonBridge modules with fail-closed agent operations:
 *   - bone add / remove / rename / reparent with cycle and uniqueness checks
 *   - vertex skin initialization and auto-bind from bind-pose world positions
 *   - weight normalize / cleanup / smooth / mirror / diagnosis
 *   - pose evaluation, skinning matrix and deformed vertex output
 *   - runtime Skeleton bridge
 * All mutations operate on validated copies and commit only on success.
 */

#include "Engine/Animation/Skeleton.h"
#include "Engine/Editor/Rig/EditorRigHierarchy.h"
#include "Engine/Editor/Rig/EditorRigPose.h"
#include "Engine/Editor/Rig/EditorRigSkeletonBridge.h"
#include "Engine/Editor/Rig/EditorSkinWeightDiagnostics.h"
#include "Engine/Editor/Rig/EditorSkinWeightDocument.h"
#include "Engine/Editor/Rig/EditorSkinWeightOperations.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace engine_agent {

using Engine::Mat4;
using Engine::Vec3;
using Engine::Rig::EditorRigBone;
using Engine::Rig::EditorRigHierarchy;
using Engine::Rig::EditorRigTransform;
using Engine::Rig::EditorSkinWeightDocument;
using Engine::Rig::SkinWeightIssue;

class AgentRigAdapter {
public:
    AgentRigAdapter() = default;

    bool HasRig() const {
        return !m_Rig.bones.empty() && m_Rig.IsValid();
    }

    bool IsValid() const {
        return HasRig() && m_Skin.IsValid() &&
               m_Skin.boneCount == m_Rig.bones.size();
    }

    const EditorRigHierarchy& Rig() const { return m_Rig; }
    const EditorSkinWeightDocument& Skin() const { return m_Skin; }

    bool SetRig(const EditorRigHierarchy& rig) {
        if (rig.bones.empty() || !rig.IsValid()) return false;
        EditorRigHierarchy working = rig;
        EditorSkinWeightDocument emptySkin;
        emptySkin.boneCount = static_cast<uint32>(working.bones.size());
        if (!working.IsValid() || !emptySkin.IsValid()) return false;
        m_Rig = std::move(working);
        m_Skin = std::move(emptySkin);
        return true;
    }

    /// Replaces the skin document when its structure is sound (finite
    /// positions/weights, non-negative weights, valid bone references and
    /// matching bone count). Weights do not have to be normalized yet so
    /// agent repair pipelines can load and normalize broken documents.
    bool SetSkin(const EditorSkinWeightDocument& skin) {
        if (!HasRig() || skin.boneCount != m_Rig.bones.size() ||
            !IsStructurallyValidSkin(skin)) {
            return false;
        }
        m_Skin = skin;
        return true;
    }

    uint32 AddBone(const std::string& name, uint32 parentBoneId,
                   const EditorRigTransform& bindLocal) {
        if (name.empty() || !bindLocal.IsValid()) return 0;
        int32 parentIndex = -1;
        if (parentBoneId != 0) {
            parentIndex =
                Engine::Rig::FindRigBoneIndex(m_Rig, parentBoneId);
            if (parentIndex < 0) return 0;
        }
        EditorRigHierarchy working = m_Rig;
        const uint32 id =
            Engine::Rig::AddRigBone(working, name, parentIndex, bindLocal);
        if (id == 0 || !working.IsValid()) return 0;
        if (working.bones.size() >
            static_cast<size_t>(0xFFFFFFFFu)) {
            return 0;
        }
        m_Rig = std::move(working);
        m_Skin.boneCount = static_cast<uint32>(m_Rig.bones.size());
        return id;
    }

    bool RemoveBone(uint32 boneId) {
        if (!HasRig() || !m_Skin.IsValid() ||
            m_Skin.boneCount != m_Rig.bones.size()) {
            return false;
        }
        EditorRigHierarchy rigWorking = m_Rig;
        EditorSkinWeightDocument skinWorking = m_Skin;
        if (!Engine::Rig::RemoveRigBoneFromSkin(rigWorking, skinWorking,
                                                boneId)) {
            return false;
        }
        if (!rigWorking.IsValid() || !skinWorking.IsValid() ||
            skinWorking.boneCount != rigWorking.bones.size()) {
            return false;
        }
        m_Rig = std::move(rigWorking);
        m_Skin = std::move(skinWorking);
        return true;
    }

    bool RenameBone(uint32 boneId, const std::string& name) {
        EditorRigHierarchy working = m_Rig;
        if (!Engine::Rig::RenameRigBone(working, boneId, name)) return false;
        m_Rig = std::move(working);
        return true;
    }

    bool SetParent(uint32 boneId, uint32 parentBoneId) {
        int32 parentIndex = -1;
        if (parentBoneId != 0) {
            parentIndex =
                Engine::Rig::FindRigBoneIndex(m_Rig, parentBoneId);
            if (parentIndex < 0) return false;
        }
        EditorRigHierarchy working = m_Rig;
        if (!Engine::Rig::SetRigParent(working, boneId, parentIndex))
            return false;
        if (!working.IsValid()) return false;
        m_Rig = std::move(working);
        return true;
    }

    bool SetBoneLocalPose(uint32 boneId,
                          const EditorRigTransform& localPose) {
        if (!localPose.IsValid()) return false;
        EditorRigHierarchy working = m_Rig;
        EditorRigBone* bone = Engine::Rig::FindRigBone(working, boneId);
        if (!bone) return false;
        bone->localPose = localPose;
        if (!working.IsValid()) return false;
        m_Rig = std::move(working);
        return true;
    }

    bool ResetPoseToBind() {
        if (!HasRig()) return false;
        EditorRigHierarchy working = m_Rig;
        for (EditorRigBone& bone : working.bones)
            bone.localPose = bone.bindLocal;
        if (!working.IsValid()) return false;
        m_Rig = std::move(working);
        return true;
    }

    bool SetVertexPositions(const std::vector<Vec3>& positions) {
        if (!HasRig()) return false;
        for (const Vec3& position : positions) {
            if (!std::isfinite(position.x) || !std::isfinite(position.y) ||
                !std::isfinite(position.z)) {
                return false;
            }
        }
        EditorSkinWeightDocument doc;
        doc.boneCount = static_cast<uint32>(m_Rig.bones.size());
        doc.vertexPositions = positions;
        doc.boneIndices.assign(positions.size(), {{0, 0, 0, 0}});
        doc.weights.assign(positions.size(), {{0.0f, 0.0f, 0.0f, 0.0f}});
        if (!doc.IsValid()) return false;
        m_Skin = std::move(doc);
        return true;
    }

    bool AutoBindFromBindPose(uint32 maxInfluences = 4) {
        if (!HasRig() || m_Skin.vertexPositions.empty() ||
            m_Skin.boneCount != m_Rig.bones.size() ||
            m_Skin.boneIndices.size() != m_Skin.vertexPositions.size() ||
            m_Skin.weights.size() != m_Skin.vertexPositions.size()) {
            return false;
        }
        std::vector<Mat4> bindWorld;
        if (!Engine::Rig::ComputeRigBindWorldMatrices(m_Rig, bindWorld) ||
            bindWorld.size() != m_Rig.bones.size()) {
            return false;
        }
        std::vector<Vec3> bonePositions;
        bonePositions.reserve(bindWorld.size());
        for (const Mat4& matrix : bindWorld) {
            const Vec3 position(matrix.data[12], matrix.data[13],
                                matrix.data[14]);
            if (!std::isfinite(position.x) || !std::isfinite(position.y) ||
                !std::isfinite(position.z)) {
                return false;
            }
            bonePositions.push_back(position);
        }
        EditorSkinWeightDocument working = m_Skin;
        if (!Engine::Rig::AutoBindSkinWeights(working, bonePositions,
                                              maxInfluences) ||
            !working.IsValid()) {
            return false;
        }
        m_Skin = std::move(working);
        return true;
    }

    bool NormalizeWeights(size_t* outNormalized = nullptr) {
        if (!HasRig() || m_Skin.boneCount != m_Rig.bones.size())
            return false;
        EditorSkinWeightDocument working = m_Skin;
        size_t normalized = 0;
        if (!Engine::Rig::NormalizeAllSkinWeights(working, &normalized) ||
            !working.IsValid()) {
            return false;
        }
        m_Skin = std::move(working);
        if (outNormalized) *outNormalized = normalized;
        return true;
    }

    bool DiagnoseWeights(std::vector<SkinWeightIssue>& outIssues) const {
        if (!HasRig() || m_Skin.boneCount != m_Rig.bones.size())
            return false;
        outIssues = Engine::Rig::DiagnoseSkinWeights(m_Skin);
        return true;
    }

    bool CleanupWeights(float32 minWeight, uint32 maxInfluences) {
        if (!HasRig() || m_Skin.boneCount != m_Rig.bones.size() ||
            !m_Skin.IsValid()) {
            return false;
        }
        EditorSkinWeightDocument working = m_Skin;
        if (!Engine::Rig::CleanupSkinWeights(working, minWeight,
                                             maxInfluences) ||
            !working.IsValid()) {
            return false;
        }
        m_Skin = std::move(working);
        return true;
    }

    bool SmoothWeights(const std::vector<uint32>& triangles,
                       uint32 iterations, float32 factor) {
        if (!HasRig() || m_Skin.boneCount != m_Rig.bones.size() ||
            !m_Skin.IsValid()) {
            return false;
        }
        EditorSkinWeightDocument working = m_Skin;
        if (!Engine::Rig::SmoothSkinWeights(working, triangles, iterations,
                                            factor) ||
            !working.IsValid()) {
            return false;
        }
        m_Skin = std::move(working);
        return true;
    }

    bool MirrorWeights(int32 axis, float32 tolerance,
                       size_t* outMirroredVertices = nullptr) {
        if (!HasRig() || m_Skin.boneCount != m_Rig.bones.size() ||
            !m_Skin.IsValid()) {
            return false;
        }
        EditorSkinWeightDocument working = m_Skin;
        std::vector<int32> mirrorMap;
        if (!Engine::Rig::BuildSkinWeightMirrorMap(working, axis, tolerance,
                                                   mirrorMap)) {
            return false;
        }
        size_t mirrored = 0;
        for (int32 source : mirrorMap) {
            if (source >= 0) ++mirrored;
        }
        if (!Engine::Rig::MirrorSkinWeights(working, mirrorMap) ||
            !working.IsValid()) {
            return false;
        }
        m_Skin = std::move(working);
        if (outMirroredVertices) *outMirroredVertices = mirrored;
        return true;
    }

    bool EvaluatePose(std::vector<Mat4>& outWorld,
                      std::vector<Mat4>& outSkinning) const {
        if (!HasRig()) return false;
        std::vector<Mat4> world;
        std::vector<Mat4> skinning;
        if (!Engine::Rig::ComputeRigPoseMatrices(m_Rig, world, skinning))
            return false;
        outWorld = std::move(world);
        outSkinning = std::move(skinning);
        return true;
    }

    bool DeformVertices(std::vector<Vec3>& outPositions) const {
        if (!IsValid()) return false;
        std::vector<Mat4> world;
        std::vector<Mat4> skinning;
        if (!Engine::Rig::ComputeRigPoseMatrices(m_Rig, world, skinning))
            return false;
        std::vector<Vec3> positions;
        if (!Engine::Rig::DeformSkinnedPositionsWithMatrices(
                m_Skin, skinning, positions)) {
            return false;
        }
        outPositions = std::move(positions);
        return true;
    }

    bool BuildRuntimeSkeleton(Engine::Skeleton& outSkeleton) const {
        if (!HasRig()) return false;
        Engine::Skeleton skeleton;
        if (!Engine::Rig::BuildEngineSkeletonFromRig(m_Rig, skeleton))
            return false;
        outSkeleton = std::move(skeleton);
        return true;
    }

private:
    static bool IsStructurallyValidSkin(
        const EditorSkinWeightDocument& doc) {
        if (doc.boneIndices.size() != doc.vertexPositions.size() ||
            doc.weights.size() != doc.vertexPositions.size()) {
            return false;
        }
        for (size_t v = 0; v < doc.vertexPositions.size(); ++v) {
            const Vec3& p = doc.vertexPositions[v];
            if (!std::isfinite(p.x) || !std::isfinite(p.y) ||
                !std::isfinite(p.z)) {
                return false;
            }
            for (int j = 0; j < 4; ++j) {
                if (doc.boneIndices[v][static_cast<size_t>(j)] >=
                        doc.boneCount &&
                    doc.boneCount != 0) {
                    return false;
                }
                const float32 weight = doc.weights[v][static_cast<size_t>(j)];
                if (!std::isfinite(weight) || weight < 0.0f) return false;
            }
        }
        return true;
    }

    EditorRigHierarchy m_Rig;
    EditorSkinWeightDocument m_Skin;
};

}  // namespace engine_agent

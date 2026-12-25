#include "Engine/Editor/Rig/RigSkinPanel.h"
#include "Engine/Editor/Rig/EditorSkinWeightOperations.h"
#include "Engine/Editor/Rig/EditorSkinWeightDiagnostics.h"
#include "Engine/Editor/Rig/EditorRigSkinSerialization.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace Engine {
namespace Rig {

    RigSkinPanel::RigSkinPanel() {
        EditorRigTransform root;
        root.translation = Vec3(0, 0, 0);
        root.rotation = Vec3(0, 0, 0);
        root.scale = Vec3(1, 1, 1);
        AddRigBone(m_Rig, "Root", -1, root);
        m_Skin.boneCount = 1;
        m_Skin.vertexPositions = {Vec3(0, 0, 0), Vec3(1, 0, 0)};
        m_Skin.boneIndices.assign(2, std::array<uint32, 4>{0, 0, 0, 0});
        m_Skin.weights.assign(2, std::array<float32, 4>{1.0f, 0, 0, 0});
    }

    void RigSkinPanel::SetStatus(bool ok, const char* okText,
                                 const char* failText) {
        m_StatusOk = ok;
        const char* text = ok ? okText : failText;
        m_Status = (text && text[0]) ? text : (ok ? "Done." : "Operation failed.");
    }

    bool RigSkinPanel::SyncTarget(const std::shared_ptr<Mesh>& mesh,
                                  const std::string& name) {
        const bool changed = (m_SelectedMesh.get() != mesh.get()) ||
                             (m_SelectedName != name);
        m_SelectedMesh = mesh;
        m_SelectedName = name;
        if (changed && mesh && mesh->IsValid())
            SetStatus(true, "Selected mesh bound. Use Load to import skin vertices.", "");
        else if (changed)
            SetStatus(true, "No editable mesh selected.", "");
        return true;
    }

    bool RigSkinPanel::ResetPoseToBind() {
        EditorRigHierarchy copy = m_Rig;
        for (EditorRigBone& bone : copy.bones) bone.localPose = bone.bindLocal;
        if (!copy.IsValid() && !copy.bones.empty()) return false;
        m_Rig = std::move(copy);
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    bool RigSkinPanel::OffsetBonePose(uint32 boneId,
                                      const Vec3& translationDelta) {
        if (!std::isfinite(translationDelta.x) ||
            !std::isfinite(translationDelta.y) ||
            !std::isfinite(translationDelta.z))
            return false;
        EditorRigBone* bone = FindRigBone(m_Rig, boneId);
        if (!bone) return false;
        EditorRigHierarchy before = m_Rig;
        bone->localPose.translation.x += translationDelta.x;
        bone->localPose.translation.y += translationDelta.y;
        bone->localPose.translation.z += translationDelta.z;
        if (!bone->localPose.IsValid() || !m_Rig.IsValid()) {
            m_Rig = std::move(before);
            return false;
        }
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    bool RigSkinPanel::OffsetBoneRotation(uint32 boneId,
                                          const Vec3& rotationDelta) {
        if (!std::isfinite(rotationDelta.x) ||
            !std::isfinite(rotationDelta.y) ||
            !std::isfinite(rotationDelta.z))
            return false;
        EditorRigBone* bone = FindRigBone(m_Rig, boneId);
        if (!bone) return false;
        EditorRigHierarchy before = m_Rig;
        bone->localPose.rotation.x += rotationDelta.x;
        bone->localPose.rotation.y += rotationDelta.y;
        bone->localPose.rotation.z += rotationDelta.z;
        if (!bone->localPose.IsValid() || !m_Rig.IsValid()) {
            m_Rig = std::move(before);
            return false;
        }
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    bool RigSkinPanel::RotateSelectedBoneYDegrees(float32 degrees) {
        if (!std::isfinite(degrees)) return false;
        const uint32 targetId =
            m_SelectedBoneId != 0u
                ? m_SelectedBoneId
                : (m_Rig.bones.empty() ? 0u : m_Rig.bones.front().id);
        if (targetId == 0u) return false;
        const float32 radians = degrees * (3.14159265358979323846f / 180.0f);
        return OffsetBoneRotation(targetId, Vec3(0.0f, radians, 0.0f));
    }

    bool RigSkinPanel::ScaleBonePose(uint32 boneId, const Vec3& scaleFactor) {
        if (!std::isfinite(scaleFactor.x) || !std::isfinite(scaleFactor.y) ||
            !std::isfinite(scaleFactor.z) || scaleFactor.x == 0.0f ||
            scaleFactor.y == 0.0f || scaleFactor.z == 0.0f)
            return false;
        EditorRigBone* bone = FindRigBone(m_Rig, boneId);
        if (!bone) return false;
        EditorRigHierarchy before = m_Rig;
        bone->localPose.scale.x *= scaleFactor.x;
        bone->localPose.scale.y *= scaleFactor.y;
        bone->localPose.scale.z *= scaleFactor.z;
        if (!bone->localPose.IsValid() || !m_Rig.IsValid()) {
            m_Rig = std::move(before);
            return false;
        }
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    bool RigSkinPanel::ResetSelectedBonePose() {
        if (m_Rig.bones.empty() || !m_Rig.IsValid()) return false;
        const uint32 targetId =
            m_SelectedBoneId != 0u ? m_SelectedBoneId : m_Rig.bones.front().id;
        EditorRigBone* bone = FindRigBone(m_Rig, targetId);
        if (!bone) return false;
        EditorRigHierarchy before = m_Rig;
        bone->localPose = bone->bindLocal;
        if (!m_Rig.IsValid()) {
            m_Rig = std::move(before);
            return false;
        }
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    bool RigSkinPanel::CopyPose() {
        EditorRigPoseSnapshot snapshot;
        if (!CaptureRigPose(m_Rig, snapshot)) return false;
        m_PoseClipboard = std::move(snapshot);
        return true;
    }

    bool RigSkinPanel::PastePose() {
        if (!m_PoseClipboard.IsValid()) return false;
        if (!ApplyRigPoseSnapshot(m_Rig, m_PoseClipboard)) return false;
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    bool RigSkinPanel::MirrorPoseX() {
        if (!MirrorRigPoseX(m_Rig)) return false;
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    bool RigSkinPanel::MirrorPoseY() {
        if (!MirrorRigPoseY(m_Rig)) return false;
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    bool RigSkinPanel::MirrorPoseZ() {
        if (!MirrorRigPoseZ(m_Rig)) return false;
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    bool RigSkinPanel::SelectBone(uint32 boneId) {
        if (!FindRigBone(m_Rig, boneId)) return false;
        m_SelectedBoneId = boneId;
        return true;
    }

    bool RigSkinPanel::RenameSelectedBone() {
        if (m_SelectedBoneId == 0) return false;
        if (!RenameRigBone(m_Rig, m_SelectedBoneId, m_BoneName))
            return false;
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    bool RigSkinPanel::RemoveSelectedBone() {
        if (m_SelectedBoneId == 0) return false;
        if (!RemoveRigBoneFromSkin(m_Rig, m_Skin, m_SelectedBoneId))
            return false;
        m_SelectedBoneId = 0;
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    uint32 RigSkinPanel::AddChildBoneToSelected(const std::string& name) {
        EditorRigTransform transform;
        transform.translation = Vec3(0, 0, 0);
        transform.rotation = Vec3(0, 0, 0);
        transform.scale = Vec3(1, 1, 1);
        int32 parentIndex = -1;
        if (m_SelectedBoneId != 0u) {
            parentIndex = FindRigBoneIndex(m_Rig, m_SelectedBoneId);
            if (parentIndex < 0) return 0u;
        }
        const uint32 id = AddRigBone(m_Rig, name, parentIndex, transform);
        if (id == 0u) return 0u;
        m_Skin.boneCount = static_cast<uint32>(m_Rig.bones.size());
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return id;
    }

    bool RigSkinPanel::ReparentSelectedBone(uint32 newParentBoneId) {
        if (m_SelectedBoneId == 0u) return false;
        const int32 boneIndex = FindRigBoneIndex(m_Rig, m_SelectedBoneId);
        if (boneIndex < 0) return false;
        int32 newParentIndex = -1;
        if (newParentBoneId != 0u) {
            newParentIndex = FindRigBoneIndex(m_Rig, newParentBoneId);
            if (newParentIndex < 0) return false;
        }
        if (m_Rig.bones[boneIndex].parentIndex == newParentIndex)
            return false; // already parented there
        EditorRigHierarchy before = m_Rig;
        if (!SetRigParent(m_Rig, m_SelectedBoneId, newParentIndex)) {
            m_Rig = std::move(before);
            return false;
        }
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    bool RigSkinPanel::SmoothWeights(uint32 iterations, float32 factor) {
        if (!m_SelectedMesh || !m_SelectedMesh->IsValid()) return false;
        if (m_Skin.vertexPositions.size() !=
            m_SelectedMesh->GetVertexCount())
            return false;
        EditorSkinWeightDocument smoothed = m_Skin;
        if (!SmoothSkinWeights(smoothed, m_SelectedMesh->GetIndices(),
                               iterations, factor))
            return false;
        m_Skin = std::move(smoothed);
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    bool RigSkinPanel::CleanupWeights(float32 minWeight,
                                      uint32 maxInfluences) {
        if (!std::isfinite(minWeight) || minWeight < 0.0f ||
            maxInfluences == 0u || maxInfluences > 4u)
            return false;
        if (m_Skin.vertexPositions.empty() || !m_Skin.IsValid()) return false;
        EditorSkinWeightDocument cleaned = m_Skin;
        if (!CleanupSkinWeights(cleaned, minWeight, maxInfluences))
            return false;
        m_Skin = std::move(cleaned);
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    bool RigSkinPanel::NormalizeWeights() {
        if (m_Skin.vertexPositions.empty()) return false;
        EditorSkinWeightDocument normalized = m_Skin;
        if (!NormalizeAllSkinWeights(normalized)) return false;
        m_Skin = std::move(normalized);
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    bool RigSkinPanel::MirrorWeights(int axis, float32 tolerance) {
        if (m_Skin.vertexPositions.empty() || !m_Skin.IsValid()) return false;
        std::vector<int32> mirrorMap;
        if (!BuildSkinWeightMirrorMap(m_Skin, axis, tolerance, mirrorMap))
            return false;
        bool hasNonSelfPair = false;
        for (size_t i = 0; i < mirrorMap.size(); ++i) {
            if (mirrorMap[i] >= 0 &&
                mirrorMap[i] != static_cast<int32>(i)) {
                hasNonSelfPair = true;
                break;
            }
        }
        if (!hasNonSelfPair) return false;
        EditorSkinWeightDocument mirrored = m_Skin;
        if (!MirrorSkinWeights(mirrored, mirrorMap)) return false;
        m_Skin = std::move(mirrored);
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    bool RigSkinPanel::CopyWeights() {
        if (m_Skin.vertexPositions.empty() || !m_Skin.IsValid()) return false;
        m_WeightClipboard = m_Skin;
        return true;
    }

    bool RigSkinPanel::PasteWeights() {
        if (!HasWeightClipboard()) return false;
        if (m_Skin.vertexPositions.empty() || !m_Skin.IsValid()) return false;
        if (m_Skin.vertexPositions.size() !=
            m_WeightClipboard.vertexPositions.size())
            return false;
        EditorSkinWeightDocument target = m_Skin;
        if (!TransferSkinWeights(m_WeightClipboard, target)) return false;
        m_Skin = std::move(target);
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    bool RigSkinPanel::PaintSelectedBoneWeightsAt(const Vec3& center) {
        if (m_SelectedBoneId == 0u) return false;
        if (!std::isfinite(center.x) || !std::isfinite(center.y) ||
            !std::isfinite(center.z))
            return false;
        if (m_Skin.vertexPositions.empty() || !m_Skin.IsValid())
            return false;
        if (!std::isfinite(m_WeightBrush.radius) ||
            m_WeightBrush.radius <= 0.0f)
            return false;
        if (!std::isfinite(m_WeightBrush.strength)) return false;
        if (!std::isfinite(m_WeightBrush.falloff) ||
            m_WeightBrush.falloff <= 0.0f)
            return false;
        if (m_WeightBrush.mirrorAxis < -1 || m_WeightBrush.mirrorAxis > 2)
            return false;
        // Skin weights index bones by their position in the rig's bone list
        // (0..boneCount-1), not by EditorRigBone::id.
        const int32 boneIndex = FindRigBoneIndex(m_Rig, m_SelectedBoneId);
        if (boneIndex < 0 ||
            static_cast<uint32>(boneIndex) >= m_Skin.boneCount)
            return false;
        SkinWeightBrushParams params = m_WeightBrush;
        params.boneId = static_cast<uint32>(boneIndex);
        EditorSkinWeightDocument painted = m_Skin;
        PaintSkinWeightBrush(painted, center, params);
        if (!painted.IsValid()) return false;
        if (painted.weights == m_Skin.weights &&
            painted.boneIndices == m_Skin.boneIndices)
            return false; // stroke changed nothing
        m_Skin = std::move(painted);
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    std::vector<float32> RigSkinPanel::SelectedBoneWeightHeatmap() const {
        if (m_SelectedBoneId == 0u || !m_Skin.IsValid()) return {};
        const int32 boneIndex = FindRigBoneIndex(m_Rig, m_SelectedBoneId);
        if (boneIndex < 0 ||
            static_cast<uint32>(boneIndex) >= m_Skin.boneCount)
            return {};
        return ComputeSkinWeightHeatmap(m_Skin,
                                        static_cast<uint32>(boneIndex));
    }

    bool RigSkinPanel::SetSkinVertexInfluence(size_t vertexIndex, uint32 slot,
                                              uint32 boneIndex,
                                              float32 weight) {
        if (!m_Skin.IsValid() || m_Skin.boneCount == 0 ||
            boneIndex >= m_Skin.boneCount)
            return false;
        EditorSkinWeightDocument working = m_Skin;
        if (!SetSkinInfluence(working, vertexIndex, slot, boneIndex, weight))
            return false;
        if (!working.IsValid()) return false;
        m_Skin = std::move(working);
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    bool RigSkinPanel::EvaluatePoseSkinning() {
        std::vector<Mat4> world;
        std::vector<Mat4> skinning;
        if (!ComputeRigPoseMatrices(m_Rig, world, skinning)) return false;
        std::vector<Vec3> deformed;
        if (!m_Skin.IsValid() || m_Skin.boneCount == 0) return false;
        if (!DeformSkinnedPositionsWithMatrices(m_Skin, skinning, deformed))
            return false;
        m_DeformedPositions = std::move(deformed);
        m_HasPoseEvaluation = true;
        return true;
    }

    bool RigSkinPanel::SaveRigFile(const std::string& path) const {
        return SaveRigHierarchyToFile(m_Rig, path);
    }

    bool RigSkinPanel::LoadRigFile(const std::string& path) {
        EditorRigHierarchy loaded;
        if (!LoadRigHierarchyFromFile(path, loaded)) return false;
        m_Rig = std::move(loaded);
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    bool RigSkinPanel::SaveSkinFile(const std::string& path) const {
        return SaveSkinWeightsToFile(m_Skin, path);
    }

    bool RigSkinPanel::LoadSkinFile(const std::string& path) {
        EditorSkinWeightDocument loaded;
        if (!LoadSkinWeightsFromFile(path, loaded)) return false;
        m_Skin = std::move(loaded);
        m_HasPoseEvaluation = false;
        m_DeformedPositions.clear();
        return true;
    }

    void RigSkinPanel::DrawToolbar() {
        ImGui::InputText("Bone Name", m_BoneName, sizeof(m_BoneName));
        ImGui::SameLine();
        if (ImGui::Button("Add Bone")) {
            EditorRigTransform transform;
            transform.scale = Vec3(1, 1, 1);
            if (AddRigBone(m_Rig, m_BoneName,
                           m_Rig.bones.empty() ? -1
                                               : static_cast<int32>(m_Rig.bones.size()) - 1,
                           transform) != 0) {
                m_Skin.boneCount = static_cast<uint32>(m_Rig.bones.size());
                SetStatus(true, "Bone added.", "");
            } else {
                SetStatus(false, "", "Add bone failed.");
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Add Child Bone")) {
            if (AddChildBoneToSelected(m_BoneName) != 0u)
                SetStatus(true, "Child bone added.", "");
            else
                SetStatus(false, "", "Add child bone failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Auto Bind")) {
            std::vector<Vec3> positions;
            for (const EditorRigBone& bone : m_Rig.bones)
                positions.push_back(bone.bindLocal.translation);
            if (AutoBindSkinWeights(m_Skin, positions, 2))
                SetStatus(true, "Auto bind applied.", "");
            else
                SetStatus(false, "", "Auto bind failed.");
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(70.0f);
        ImGui::InputFloat("##CleanMinWeight", &m_CleanMinWeight, 0.0f, 0.0f,
                          "%.3f");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(55.0f);
        ImGui::InputInt("##CleanMaxInfluences", &m_CleanMaxInfluences);
        ImGui::SameLine();
        if (ImGui::Button("Clean Weights")) {
            const bool validLimit =
                m_CleanMaxInfluences > 0 && m_CleanMaxInfluences <= 4;
            if (validLimit &&
                CleanupWeights(m_CleanMinWeight,
                               static_cast<uint32>(m_CleanMaxInfluences)))
                SetStatus(true, "Weights cleaned.", "");
            else
                SetStatus(false, "", "Cleanup failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Smooth Weights")) {
            if (SmoothWeights())
                SetStatus(true, "Weights smoothed.", "");
            else
                SetStatus(false, "", "Smooth weights failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Normalize Weights")) {
            if (NormalizeWeights())
                SetStatus(true, "Weights normalized.", "");
            else
                SetStatus(false, "", "Normalize failed (invalid or already normalized).");
        }
        ImGui::SameLine();
        if (ImGui::Button("Load Selected Mesh")) {
            if (m_SelectedMesh && m_SelectedMesh->IsValid()) {
                m_Skin.vertexPositions.clear();
                m_Skin.boneIndices.clear();
                m_Skin.weights.clear();
                for (const Vertex3D& v : m_SelectedMesh->GetVertices()) {
                    m_Skin.vertexPositions.push_back(v.position);
                    std::array<uint32, 4> indices{0, 0, 0, 0};
                    std::array<float32, 4> weights{1.0f, 0.0f, 0.0f, 0.0f};
                    m_Skin.boneIndices.push_back(indices);
                    m_Skin.weights.push_back(weights);
                }
                if (m_Skin.boneCount == 0) m_Skin.boneCount = 1;
                for (auto& indices : m_Skin.boneIndices)
                    for (uint32& idx : indices)
                        if (idx >= m_Skin.boneCount) idx = 0;
                SetStatus(true, "Selected mesh imported into skin document.", "");
            } else {
                SetStatus(false, "", "No valid selected mesh.");
            }
        }
        ImGui::SameLine();
        ImGui::InputText("File", m_FilePath, sizeof(m_FilePath));
        ImGui::SameLine();
        if (ImGui::Button("Save Rig")) {
            if (SaveRigFile(m_FilePath))
                SetStatus(true, "Rig saved.", "");
            else
                SetStatus(false, "", "Save failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Load Rig")) {
            if (LoadRigFile(m_FilePath))
                SetStatus(true, "Rig loaded.", "");
            else
                SetStatus(false, "", "Load failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Reset Pose")) {
            if (ResetPoseToBind())
                SetStatus(true, "Pose reset to bind.", "");
            else
                SetStatus(false, "", "Reset pose failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Pose Root +X")) {
            const uint32 rootId =
                m_Rig.bones.empty() ? 0u : m_Rig.bones.front().id;
            if (rootId != 0 && OffsetBonePose(rootId, Vec3(0.25f, 0, 0)))
                SetStatus(true, "Pose translated.", "");
            else
                SetStatus(false, "", "Pose update failed.");
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(150.0f);
        ImGui::InputFloat3("Pose Rotate (deg)", m_RotateDegrees);
        ImGui::SameLine();
        if (ImGui::Button("Rotate Bone")) {
            const uint32 targetId =
                m_SelectedBoneId != 0u
                    ? m_SelectedBoneId
                    : (m_Rig.bones.empty() ? 0u : m_Rig.bones.front().id);
            const float kDegToRad = 3.14159265358979323846f / 180.0f;
            if (targetId != 0 &&
                OffsetBoneRotation(
                    targetId,
                    Vec3(m_RotateDegrees[0] * kDegToRad,
                         m_RotateDegrees[1] * kDegToRad,
                         m_RotateDegrees[2] * kDegToRad)))
                SetStatus(true, "Bone rotated.", "");
            else
                SetStatus(false, "", "Bone rotation failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Pose Rot Y +15")) {
            if (RotateSelectedBoneYDegrees(15.0f))
                SetStatus(true, "Bone rotated +15 Y.", "");
            else
                SetStatus(false, "", "Bone rotation failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Pose Rot Y -15")) {
            if (RotateSelectedBoneYDegrees(-15.0f))
                SetStatus(true, "Bone rotated -15 Y.", "");
            else
                SetStatus(false, "", "Bone rotation failed.");
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(120.0f);
        ImGui::InputFloat3("Pose Scale", m_ScaleFactor);
        ImGui::SameLine();
        if (ImGui::Button("Scale Bone")) {
            const uint32 targetId =
                m_SelectedBoneId != 0u
                    ? m_SelectedBoneId
                    : (m_Rig.bones.empty() ? 0u : m_Rig.bones.front().id);
            if (targetId != 0 &&
                ScaleBonePose(targetId,
                              Vec3(m_ScaleFactor[0], m_ScaleFactor[1],
                                   m_ScaleFactor[2])))
                SetStatus(true, "Bone scaled.", "");
            else
                SetStatus(false, "", "Bone scale failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Reset Selected Pose")) {
            if (ResetSelectedBonePose())
                SetStatus(true, "Selected bone pose reset.", "");
            else
                SetStatus(false, "", "Reset selected pose failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Evaluate Skin")) {
            if (EvaluatePoseSkinning())
                SetStatus(true, "Pose and skinning evaluated.", "");
            else
                SetStatus(false, "", "Evaluate failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Copy Pose")) {
            if (CopyPose())
                SetStatus(true, "Pose copied.", "");
            else
                SetStatus(false, "", "Copy pose failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Paste Pose")) {
            if (PastePose())
                SetStatus(true, "Pose pasted.", "");
            else
                SetStatus(false, "", "Paste pose failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Mirror Pose X")) {
            if (MirrorPoseX())
                SetStatus(true, "Pose mirrored on X.", "");
            else
                SetStatus(false, "", "Mirror pose failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Mirror Pose Y")) {
            if (MirrorPoseY())
                SetStatus(true, "Pose mirrored on Y.", "");
            else
                SetStatus(false, "", "Mirror pose failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Mirror Pose Z")) {
            if (MirrorPoseZ())
                SetStatus(true, "Pose mirrored on Z.", "");
            else
                SetStatus(false, "", "Mirror pose failed.");
        }
    }

    void RigSkinPanel::DrawRig() {
        ImGui::BeginChild("##RigList", ImVec2(0, 0), true);
        ImGui::Text("Bones: %zu", m_Rig.bones.size());
        for (const EditorRigBone& bone : m_Rig.bones) {
            ImGui::PushID(static_cast<int>(bone.id));
            char label[96];
            std::snprintf(label, sizeof(label), "#%u %s parent:%d", bone.id,
                          bone.name.c_str(), bone.parentIndex);
            if (ImGui::Selectable(label, m_SelectedBoneId == bone.id))
                SelectBone(bone.id);
            ImGui::PopID();
        }
        if (m_SelectedBoneId != 0u) {
            if (ImGui::Button("Rename Bone")) {
                if (RenameSelectedBone())
                    SetStatus(true, "Bone renamed.", "");
                else
                    SetStatus(false, "", "Rename bone failed.");
            }
            ImGui::SameLine();
            if (ImGui::Button("Remove Bone")) {
                if (RemoveSelectedBone())
                    SetStatus(true, "Bone removed.", "");
                else
                    SetStatus(false, "", "Remove bone failed.");
            }
            ImGui::SameLine();
            if (ImGui::Button("Mirror Pose")) {
                if (MirrorPoseX())
                    SetStatus(true, "Pose mirrored.", "");
                else
                    SetStatus(false, "", "Mirror pose failed.");
            }
            ImGui::InputInt("New Parent ID", &m_ReparentParentId);
            if (ImGui::Button("Reparent")) {
                if (m_ReparentParentId >= 0 &&
                    ReparentSelectedBone(
                        static_cast<uint32>(m_ReparentParentId)))
                    SetStatus(true, "Bone reparented.", "");
                else
                    SetStatus(false, "", "Reparent failed.");
            }
        }
        ImGui::EndChild();
    }

    void RigSkinPanel::DrawSkin() {
        ImGui::BeginChild("##SkinList", ImVec2(0, 0), true);
        ImGui::InputText("Skin File", m_SkinFilePath,
                         sizeof(m_SkinFilePath));
        if (ImGui::Button("Save Skin")) {
            if (SaveSkinFile(m_SkinFilePath))
                SetStatus(true, "Skin saved.", "");
            else
                SetStatus(false, "", "Save skin failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Load Skin")) {
            if (LoadSkinFile(m_SkinFilePath))
                SetStatus(true, "Skin loaded.", "");
            else
                SetStatus(false, "", "Load skin failed.");
        }
        ImGui::Separator();
        if (!m_SelectedName.empty())
            ImGui::Text("Selected Mesh: %s", m_SelectedName.c_str());
        ImGui::Text("Vertices: %zu  Bones: %u", m_Skin.vertexPositions.size(),
                    m_Skin.boneCount);
        if (m_HasPoseEvaluation)
            ImGui::Text("Deformed Vertices: %zu", m_DeformedPositions.size());
        else
            ImGui::TextDisabled("Pose not evaluated.");
        const auto issues = DiagnoseSkinWeights(m_Skin);
        if (issues.empty())
            ImGui::TextColored(ImVec4(0.55f, 0.85f, 0.55f, 1.0f),
                               "Skin weights valid.");
        else
            ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.40f, 1.0f),
                               "Issues: %zu", issues.size());
        ImGui::Separator();
        ImGui::Text("Skin Weight Tools");
        if (ImGui::Button("Mirror Weights X")) {
            if (MirrorWeights(0))
                SetStatus(true, "Weights mirrored on X.", "");
            else
                SetStatus(false, "", "Mirror weights failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Mirror Weights Y")) {
            if (MirrorWeights(1))
                SetStatus(true, "Weights mirrored on Y.", "");
            else
                SetStatus(false, "", "Mirror weights failed.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Mirror Weights Z")) {
            if (MirrorWeights(2))
                SetStatus(true, "Weights mirrored on Z.", "");
            else
                SetStatus(false, "", "Mirror weights failed.");
        }
        if (ImGui::Button("Copy Weights")) {
            if (CopyWeights())
                SetStatus(true, "Weights copied.", "");
            else
                SetStatus(false, "", "Copy weights failed.");
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(!HasWeightClipboard());
        if (ImGui::Button("Paste Weights")) {
            if (PasteWeights())
                SetStatus(true, "Weights pasted.", "");
            else
                SetStatus(false, "", "Paste weights failed.");
        }
        ImGui::EndDisabled();
        ImGui::Separator();
        ImGui::Text("Weight Paint");
        ImGui::SliderFloat("Radius##WeightBrush", &m_WeightBrush.radius,
                           0.1f, 5.0f);
        ImGui::SliderFloat("Strength##WeightBrush", &m_WeightBrush.strength,
                           0.0f, 1.0f);
        ImGui::SliderFloat("Falloff##WeightBrush", &m_WeightBrush.falloff,
                           1.0f, 4.0f);
        int mirrorIndex = m_WeightBrush.mirrorAxis + 1;
        const char* mirrorLabels[] = {"None", "X", "Y", "Z"};
        if (ImGui::Combo("Mirror##WeightBrush", &mirrorIndex, mirrorLabels,
                         IM_ARRAYSIZE(mirrorLabels)))
            m_WeightBrush.mirrorAxis = mirrorIndex - 1;
        ImGui::InputFloat3("Brush Center", m_BrushCenter);
        if (ImGui::Button("Paint Weights (Selected Bone)")) {
            if (PaintSelectedBoneWeightsAt(
                    Vec3(m_BrushCenter[0], m_BrushCenter[1], m_BrushCenter[2])))
                SetStatus(true, "Bone weights painted.", "");
            else
                SetStatus(false, "", "Paint weights failed.");
        }
        ImGui::Separator();
        ImGui::Text("Selected Bone Heatmap");
        const std::vector<float32> heatmap = SelectedBoneWeightHeatmap();
        if (heatmap.empty()) {
            ImGui::TextDisabled("Select a bone to preview weights.");
        } else {
            size_t weighted = 0u;
            for (float32 value : heatmap)
                if (value > 0.0f) ++weighted;
            ImGui::Text("Weighted Vertices: %zu / %zu", weighted,
                        heatmap.size());
        }
        ImGui::Separator();
        ImGui::Text("Vertex Influence");
        ImGui::InputInt("Vertex Index", &m_InfluenceVertex);
        ImGui::InputInt("Slot", &m_InfluenceSlot);
        ImGui::InputInt("Bone Index", &m_InfluenceBone);
        ImGui::InputFloat("Weight", &m_InfluenceWeight, 0.05f, 0.0f, "%.2f");
        if (ImGui::Button("Set Vertex Influence")) {
            if (m_InfluenceVertex >= 0 && m_InfluenceSlot >= 0 &&
                m_InfluenceBone >= 0 &&
                SetSkinVertexInfluence(static_cast<size_t>(m_InfluenceVertex),
                                       static_cast<uint32>(m_InfluenceSlot),
                                       static_cast<uint32>(m_InfluenceBone),
                                       m_InfluenceWeight))
                SetStatus(true, "Vertex influence set.", "");
            else
                SetStatus(false, "", "Set vertex influence failed.");
        }
        ImGui::EndChild();
    }

    void RigSkinPanel::OnImGui() {
        if (!m_Visible) return;
        ImGui::SetNextWindowSize(ImVec2(980.0f, 620.0f), ImGuiCond_FirstUseEver);
        if (!ImGui::Begin("Rig and Skin", &m_Visible)) {
            ImGui::End();
            return;
        }
        ImGui::PushStyleColor(ImGuiCol_Text,
                              m_StatusOk ? ImVec4(0.55f, 0.85f, 0.55f, 1.0f)
                                         : ImVec4(0.95f, 0.45f, 0.40f, 1.0f));
        ImGui::TextWrapped("%s", m_Status.c_str());
        ImGui::PopStyleColor();
        ImGui::Separator();
        DrawToolbar();
        ImGui::Separator();
        if (ImGui::BeginTable("##RigSkinWorkspace", 2,
                              ImGuiTableFlags_Resizable |
                                  ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableSetupColumn("Rig", ImGuiTableColumnFlags_WidthFixed, 300.0f);
            ImGui::TableSetupColumn("Skin", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            DrawRig();
            ImGui::TableSetColumnIndex(1);
            DrawSkin();
            ImGui::EndTable();
        }
        ImGui::End();
    }

} // namespace Rig
} // namespace Engine

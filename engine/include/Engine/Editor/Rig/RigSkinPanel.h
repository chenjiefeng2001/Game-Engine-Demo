#pragma once

/**
 * @file RigSkinPanel.h
 * @brief Dockable rig and skin weight editor panel (9.433).
 */

#include "Engine/Types.h"
#include "Engine/Core/Renderer/Mesh.h"
#include "Engine/Editor/Rig/EditorRigHierarchy.h"
#include "Engine/Editor/Rig/EditorSkinWeightDocument.h"
#include "Engine/Editor/Rig/EditorRigPose.h"
#include "Engine/Editor/Rig/EditorSkinWeightBrush.h"

#include <imgui.h>
#include <string>

namespace Engine {
namespace Rig {

    class RigSkinPanel {
    public:
        RigSkinPanel();
        ~RigSkinPanel() = default;
        RigSkinPanel(const RigSkinPanel&) = delete;
        RigSkinPanel& operator=(const RigSkinPanel&) = delete;

        void OnImGui();
        void SetVisible(bool visible) { m_Visible = visible; }
        bool IsVisible() const { return m_Visible; }

        bool SyncTarget(const std::shared_ptr<Mesh>& mesh,
                        const std::string& name);
        const std::string& SelectedName() const { return m_SelectedName; }

        EditorRigHierarchy& Rig() { return m_Rig; }
        const EditorRigHierarchy& Rig() const { return m_Rig; }
        EditorSkinWeightDocument& Skin() { return m_Skin; }
        const EditorSkinWeightDocument& Skin() const { return m_Skin; }

        bool ResetPoseToBind();
        bool OffsetBonePose(uint32 boneId, const Vec3& translationDelta);
        /// Adds @p rotationDelta (Euler radians, xyz) to the bone's local pose
        /// rotation and clears stale pose evaluation. Rejects non-finite
        /// deltas, unknown bones and invalid results (rig restored).
        bool OffsetBoneRotation(uint32 boneId, const Vec3& rotationDelta);
        /// Rotates the selected bone (or the root when no bone is selected)
        /// by @p degrees about the Y axis (quick pose preset). Rejects
        /// non-finite angles and empty rigs.
        bool RotateSelectedBoneYDegrees(float32 degrees);
        /// Multiplies a bone's local pose scale component-wise by
        /// @p scaleFactor. Rejects non-finite/zero factors, unknown bones and
        /// invalid results (rig restored); clears stale pose evaluation.
        bool ScaleBonePose(uint32 boneId, const Vec3& scaleFactor);
        /// Resets the selected bone's local pose to its bind pose (root when
        /// nothing is selected). Rejects empty/invalid rigs, unknown selected
        /// bones and invalid results; clears stale pose evaluation on success.
        bool ResetSelectedBonePose();
        bool CopyPose();
        bool PastePose();
        bool MirrorPoseX();
        /// Mirrors every bone's local pose across Y=0 (XZ plane): flips Y
        /// translation and X/Z rotation.
        bool MirrorPoseY();
        /// Mirrors every bone's local pose across Z=0 (XY plane): flips Z
        /// translation and X/Y rotation.
        bool MirrorPoseZ();
        bool SmoothWeights(uint32 iterations = 1u, float32 factor = 0.5f);
        /// Cleans skin weights with explicit prune threshold and influence
        /// limit (mainstream Clean/Limit Total). Rejects non-finite or
        /// negative minWeight, maxInfluences outside 1..4, and invalid/empty
        /// documents without touching the skin; clears stale pose evaluation
        /// on success.
        bool CleanupWeights(float32 minWeight, uint32 maxInfluences);
        /// Normalizes all weighted vertices (sum>0) to sum to 1; rejects
        /// invalid documents, unweighted-only no-ops and non-finite inputs
        /// without touching the skin. Success clears stale pose evaluation.
        bool NormalizeWeights();
        /// Mirrors skin weights across world axis (0=X, 1=Y, 2=Z) using a
        /// geometry symmetry map within @p tolerance. Rejects invalid/empty
        /// documents, invalid axis/tolerance and meshes with no non-self
        /// mirror pair; clears stale pose evaluation on success.
        bool MirrorWeights(int axis, float32 tolerance = 1e-4f);
        /// Copies the current skin weight document to the weight clipboard.
        bool CopyWeights();
        /// Transfers clipboard weights onto the current skin document when
        /// vertex counts match (Fail-Closed, clears stale pose evaluation).
        bool PasteWeights();
        bool HasWeightClipboard() const {
            return m_WeightClipboard.vertexPositions.size() > 0u &&
                   m_WeightClipboard.IsValid();
        }
        SkinWeightBrushParams& WeightBrush() { return m_WeightBrush; }
        const SkinWeightBrushParams& WeightBrush() const {
            return m_WeightBrush;
        }
        /// Paints the selected bone's skin weights around @p center using
        /// the panel's weight brush settings (radius/strength/falloff/
        /// mirror axis). Rejects without touching the skin when no bone is
        /// selected, the document is empty/invalid, the brush parameters
        /// are non-finite or out of range, or the stroke changes no weight.
        bool PaintSelectedBoneWeightsAt(const Vec3& center);
        /// Returns the normalized 0..1 per-vertex heatmap of the selected
        /// bone's weight (same rig-index mapping as the weight brush).
        /// Empty when no bone is selected, the document is invalid or the
        /// selected bone's index is outside the document's bone count.
        std::vector<float32> SelectedBoneWeightHeatmap() const;
        /// Sets one influence slot (0..3) of a skin vertex to a rig bone
        /// index and weight, then normalizes that vertex. Rejects invalid
        /// documents, out-of-range vertex/slot/bone index, non-finite or
        /// negative weights and invalid results without touching the skin.
        bool SetSkinVertexInfluence(size_t vertexIndex, uint32 slot,
                                    uint32 boneIndex, float32 weight);
        bool SelectBone(uint32 boneId);
        uint32 SelectedBoneId() const { return m_SelectedBoneId; }
        /// Renames the selected bone using the Bone Name input's text.
        bool RenameSelectedBone();
        /// Removes the selected bone (and descendants) from the rig while
        /// remapping skin weights into the surviving root.
        bool RemoveSelectedBone();
        /// Adds a new bone named @p name as a child of the selected bone (or
        /// as a root when no bone is selected) with an identity local
        /// transform, syncs the skin document's bone count and clears stale
        /// pose evaluation. Returns the new bone id, or 0 on failure (empty
        /// or duplicate name, invalid state).
        uint32 AddChildBoneToSelected(const std::string& name);
        /// Reparents the selected bone to the bone with id @p newParentBoneId
        /// (0 makes it a root). Rejects when no bone is selected, the parent
        /// id is unknown, the parent is unchanged, or the move would create a
        /// cycle. Clears stale pose evaluation on success.
        bool ReparentSelectedBone(uint32 newParentBoneId);
        bool HasPoseClipboard() const { return m_PoseClipboard.IsValid(); }
        bool EvaluatePoseSkinning();
        bool HasPoseEvaluation() const { return m_HasPoseEvaluation; }
        const std::vector<Vec3>& DeformedPositions() const {
            return m_DeformedPositions;
        }
        bool SaveRigFile(const std::string& path) const;
        bool LoadRigFile(const std::string& path);
        bool SaveSkinFile(const std::string& path) const;
        bool LoadSkinFile(const std::string& path);

    private:
        void DrawToolbar();
        void DrawRig();
        void DrawSkin();
        void SetStatus(bool ok, const char* okText, const char* failText);

        bool m_Visible = false;
        EditorRigHierarchy m_Rig;
        EditorSkinWeightDocument m_Skin;
        std::shared_ptr<Mesh> m_SelectedMesh;
        std::string m_SelectedName;
        std::vector<Vec3> m_DeformedPositions;
        bool m_HasPoseEvaluation = false;
        EditorRigPoseSnapshot m_PoseClipboard;
        EditorSkinWeightDocument m_WeightClipboard;
        uint32 m_SelectedBoneId = 0;
        SkinWeightBrushParams m_WeightBrush;
        float m_BrushCenter[3] = {0.0f, 0.0f, 0.0f};
        int m_InfluenceVertex = 0;
        int m_InfluenceSlot = 0;
        int m_InfluenceBone = 0;
        float m_InfluenceWeight = 0.5f;
        int m_ReparentParentId = 0;
        float m_CleanMinWeight = 0.01f;
        int m_CleanMaxInfluences = 4;
        float m_RotateDegrees[3] = {0.0f, 15.0f, 0.0f};
        float m_ScaleFactor[3] = {1.0f, 1.0f, 1.0f};
        char m_BoneName[64] = "Bone";
        char m_FilePath[260] = "rig_skin.json";
        char m_SkinFilePath[260] = "rig_skin_weights.json";
        bool m_StatusOk = true;
        std::string m_Status = "Rig and skin ready.";
    };

} // namespace Rig
} // namespace Engine

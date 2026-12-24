#include "Engine/Editor/Rig/RigSkinPanel.h"
#include "Engine/Editor/Rig/EditorSkinWeightOperations.h"
#include "Engine/Editor/Rig/EditorSkinWeightDiagnostics.h"
#include "Engine/Editor/Rig/EditorRigSkinSerialization.h"

#include <algorithm>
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
        if (ImGui::Button("Clean Weights")) {
            if (CleanupSkinWeights(m_Skin, 0.01f, 4))
                SetStatus(true, "Weights cleaned.", "");
            else
                SetStatus(false, "", "Cleanup failed.");
        }
        ImGui::SameLine();
        ImGui::InputText("File", m_FilePath, sizeof(m_FilePath));
        ImGui::SameLine();
        if (ImGui::Button("Save")) {
            if (SaveRigHierarchyToFile(m_Rig, m_FilePath))
                SetStatus(true, "Rig saved.", "");
            else
                SetStatus(false, "", "Save failed.");
        }
    }

    void RigSkinPanel::DrawRig() {
        ImGui::BeginChild("##RigList", ImVec2(0, 0), true);
        ImGui::Text("Bones: %zu", m_Rig.bones.size());
        for (const EditorRigBone& bone : m_Rig.bones) {
            ImGui::Text("#%u %s parent:%d", bone.id, bone.name.c_str(),
                        bone.parentIndex);
        }
        ImGui::EndChild();
    }

    void RigSkinPanel::DrawSkin() {
        ImGui::BeginChild("##SkinList", ImVec2(0, 0), true);
        ImGui::Text("Vertices: %zu  Bones: %u", m_Skin.vertexPositions.size(),
                    m_Skin.boneCount);
        const auto issues = DiagnoseSkinWeights(m_Skin);
        if (issues.empty())
            ImGui::TextColored(ImVec4(0.55f, 0.85f, 0.55f, 1.0f),
                               "Skin weights valid.");
        else
            ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.40f, 1.0f),
                               "Issues: %zu", issues.size());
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

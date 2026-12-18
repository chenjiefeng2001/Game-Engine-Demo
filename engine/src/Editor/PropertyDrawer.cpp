/**
 * @file PropertyDrawer.cpp
 * @brief 组件标题栏绘制（9.307 清理后唯一保留的助手）
 */

#include "Engine/Editor/PropertyDrawer.h"

#include <imgui.h>

namespace Engine { namespace Inspector {

    bool DrawComponentHeader(const char* name, bool* enabled,
                             std::function<void()> contextMenu) {
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4, 3));

        // 行背景
        ImVec2 headerMin = ImGui::GetCursorScreenPos();
        ImVec2 headerMax = ImVec2(headerMin.x + ImGui::GetContentRegionAvail().x,
                                  headerMin.y + ImGui::GetFrameHeightWithSpacing());
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->AddRectFilled(headerMin, headerMax,
                                IM_COL32(60, 60, 60, 255));

        // 启用/禁用复选框
        bool changed = false;
        if (enabled) {
            ImGui::SetCursorScreenPos(ImVec2(headerMin.x + 4, headerMin.y + 2));
            changed = ImGui::Checkbox("##enabled", enabled);
            ImGui::SameLine();
        }

        // 标题（用不同颜色区分启用/禁用）
        if (enabled && !*enabled) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.5f, 0.5f, 0.5f, 1.0f));
        }

        bool open = ImGui::CollapsingHeader(name, ImGuiTreeNodeFlags_DefaultOpen);
        ImGui::SameLine();

        // 设置齿轮菜单
        if (contextMenu) {
            float lineHeight = ImGui::GetFrameHeight();
            ImGui::SetCursorPosX(ImGui::GetWindowWidth() - lineHeight - 8);
            if (ImGui::Button("...", ImVec2(lineHeight, lineHeight))) {
                ImGui::OpenPopup("##component_menu");
            }
            if (ImGui::BeginPopup("##component_menu")) {
                contextMenu();
                ImGui::EndPopup();
            }
        }

        if (enabled && !*enabled) {
            ImGui::PopStyleColor();
        }

        ImGui::PopStyleVar();

        if (open) {
            ImGui::Indent();
        }

        (void)changed; // 返回值语义保持：是否修改启用状态由调用方读 *enabled
        return open;
    }

}} // namespace Engine::Inspector

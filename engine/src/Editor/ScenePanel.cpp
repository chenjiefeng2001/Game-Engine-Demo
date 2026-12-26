#include "Engine/Editor/ScenePanel.h"
#include "Engine/SceneHierarchyPanel.h"
#include "Engine/Editor/SceneViewerPanel.h"
#include "Engine/Editor/SceneManagerPanel.h"
#include "Engine/Core/GameObject/GameObject.h"
#include <imgui.h>

namespace Engine {

    ScenePanel::ScenePanel() = default;

    void ScenePanel::RegisterPanels(SceneHierarchyPanel* hierarchy,
                                    SceneViewerPanel*    viewer,
                                    SceneManagerPanel*   manager) {
        m_Hierarchy = hierarchy;
        m_Viewer    = viewer;
        m_Manager   = manager;

        // 通过中介者建立面板间通信
        m_Mediator.RegisterHierarchy(hierarchy);
        m_Mediator.RegisterViewer(viewer);
        m_Mediator.RegisterManager(manager);

        // SceneViewer 选中场景时通过中介者同步高亮/全局回调
        if (m_Viewer) {
            m_Viewer->SetSceneSelectCallback([this](const std::string& sceneName) {
                SceneSelectionEvent event;
                event.sceneName = sceneName;
                event.source = SceneSelectionSource::Viewer;
                m_Mediator.OnSceneSelected(event);
            });
        }

        // SceneManager 切换场景组时通过中介者高亮整组
        if (m_Manager) {
            m_Manager->SetSceneSwitchCallback([this](const std::string& groupName) {
                SceneSelectionEvent event;
                event.sceneName = groupName;
                event.source = SceneSelectionSource::Manager;
                m_Mediator.OnSceneSelected(event);
            });
        }

        // Hierarchy 选中实体时通过中介者同步查看器/全局回调。
        // 用监听器列表而不是 SetSelectionCallback：后者已被 EngineEditor
        // 用于 Inspector 路由，直接覆盖会让 Inspector 停止刷新。
        if (m_Hierarchy) {
            if (m_HierarchyListenerId != 0) {
                m_Hierarchy->RemoveSelectionListener(m_HierarchyListenerId);
                m_HierarchyListenerId = 0;
            }
            m_HierarchyListenerId = m_Hierarchy->AddSelectionListener(
                [this](GameObject* obj) {
                    SceneSelectionEvent event;
                    event.source = SceneSelectionSource::Hierarchy;
                    if (m_Hierarchy && m_Hierarchy->GetScene())
                        event.sceneName = m_Hierarchy->GetScene()->GetName();
                    if (obj) {
                        event.objectName = obj->GetName();
                        event.objectId = obj->GetID();
                    }
                    m_Mediator.OnSceneSelected(event);
                });
        }
    }

    void ScenePanel::SetMode(ScenePanelMode mode) {
        m_Mode = mode;
    }

    void ScenePanel::OnImGui() {
        if (!m_Visible) return;

        if (m_Mode == ScenePanelMode::Tabbed) {
            // ── 合并模式：单个窗口中用 TabBar ──
            ImGui::Begin("Scene Panel", &m_Visible);

            if (ImGui::BeginTabBar("ScenePanelTabs", ImGuiTabBarFlags_None)) {
                // Tab 1: 实体层级树
                if (ImGui::BeginTabItem("Hierarchy")) {
                    DrawHierarchyTab();
                    ImGui::EndTabItem();
                }

                // Tab 2: 场景查看器
                if (ImGui::BeginTabItem("Scene Viewer")) {
                    DrawViewerTab();
                    ImGui::EndTabItem();
                }

                // Tab 3: 场景管理器
                if (ImGui::BeginTabItem("Scene Manager")) {
                    DrawManagerTab();
                    ImGui::EndTabItem();
                }

                ImGui::EndTabBar();
            }

            ImGui::End();
        }
        // Split 模式下，ScenePanel 不渲染任何东西
        // 三个面板各自通过 EngineEditor 的其他渲染路径独立显示
    }

    void ScenePanel::DrawHierarchyTab() {
        if (m_Hierarchy) {
            m_Hierarchy->OnImGui();
        } else {
            ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.0f, 1.0f),
                               "Hierarchy panel not registered.");
        }
    }

    void ScenePanel::DrawViewerTab() {
        if (m_Viewer) {
            m_Viewer->OnImGui();
        } else {
            ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.0f, 1.0f),
                               "Viewer panel not registered.");
        }
    }

    void ScenePanel::DrawManagerTab() {
        if (m_Manager) {
            m_Manager->OnImGui();
        } else {
            ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.0f, 1.0f),
                               "Manager panel not registered.");
        }
    }

} // namespace Engine
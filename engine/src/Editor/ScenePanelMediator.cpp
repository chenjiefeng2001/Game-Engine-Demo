#include "Engine/Editor/ScenePanelMediator.h"
#include "Engine/Editor/EditorScenePanelLinkTools.h"
#include "Engine/SceneHierarchyPanel.h"
#include "Engine/Editor/SceneViewerPanel.h"
#include "Engine/Editor/SceneManagerPanel.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/SceneManager.h"
#include "Engine/Core/Log.h"

#include <algorithm>

namespace Engine {

    namespace {
        /// 场景组名是否真实存在（中介者只对已知名称产生副作用）。
        bool HasSceneGroup(const std::string& name) {
            for (const auto& group : SceneManager::GetSceneGroups())
                if (group.groupName == name) return true;
            return false;
        }

        /// 场景名是否可知：已加载场景，或任意场景组的 master/sub 场景。
        /// 查看器列表同时包含 Level 场景与场景组成员，故两者都要认。
        bool HasKnownScene(const std::string& name) {
            const std::vector<std::string> loaded =
                SceneManager::GetLoadedSceneNames();
            if (std::find(loaded.begin(), loaded.end(), name) != loaded.end())
                return true;

            for (const auto& group : SceneManager::GetSceneGroups()) {
                if (group.masterScene == name) return true;
                for (const auto& sub : group.subScenes)
                    if (sub.sceneName == name) return true;
            }
            return false;
        }
    } // namespace

    void ScenePanelMediator::OnSceneSelected(const SceneSelectionEvent& event) {
        using namespace EditorScenePanelLink;

        // 1. 反向同步 SceneHierarchyPanel：只有层级之外的来源（视图拾取、
        //    Gizmo、外部脚本）携带对象名时才定位，避免层级自身选中回灌成环。
        if (m_Hierarchy && WantsObjectSelection(event)) {
            if (!m_Hierarchy->SelectObjectByName(event.objectName)) {
                Log::Info("[Mediator] object '{}' not found in hierarchy scene",
                          TrimName(event.objectName));
            }
        }

        // 2. 同步 SceneViewerPanel：动作由纯逻辑解析，未知名称不清空高亮。
        if (m_Viewer) {
            if (WantsFocusOnScene(event)) m_Viewer->FocusOnScene(event.sceneName);

            const HighlightRequest request =
                ResolveHighlightRequest(event, &HasSceneGroup, &HasKnownScene);
            switch (request.action) {
                case HighlightAction::ClearHighlights:
                    m_Viewer->ClearHighlights();
                    break;
                case HighlightAction::HighlightScene:
                    m_Viewer->HighlightScene(request.target);
                    break;
                case HighlightAction::HighlightGroup:
                    m_Viewer->HighlightGroup(request.target);
                    break;
                case HighlightAction::None:
                default:
                    break;  // 保持当前高亮
            }
        }

        // 3. 全局回调（EngineEditor 用它更新 Inspector）
        if (m_GlobalSelectionCallback) {
            m_GlobalSelectionCallback(event);
        }
    }

    void ScenePanelMediator::OnSceneLoaded(const std::string& sceneName) {
        Log::Info("[Mediator] Scene loaded: {}", sceneName);
        if (m_Viewer) m_Viewer->Refresh();
    }

    void ScenePanelMediator::OnSceneUnloaded(const std::string& sceneName) {
        Log::Info("[Mediator] Scene unloaded: {}", sceneName);
        if (m_Viewer) {
            m_Viewer->ClearHighlights();
            m_Viewer->Refresh();
        }
    }

    void ScenePanelMediator::OnSoloModeChanged(const std::string& soloSceneName, bool active) {
        // 空名称视为退出 Solo：不接受"当前正在 solo 某个名字为空的场景"。
        const bool valid = EditorScenePanelLink::IsSoloRequestValid(soloSceneName, active);
        m_SoloActive = valid;
        m_SoloSceneName = valid
                              ? EditorScenePanelLink::TrimName(soloSceneName)
                              : std::string();

        // Hierarchy：solo 的就是当前编辑场景时，把大纲恢复到全部可见，
        // 保证 solo 视图里的每个物体都可达；不静默切换编辑场景。
        if (m_Hierarchy && m_SoloActive) {
            Scene* scene = m_Hierarchy->GetScene();
            if (scene && scene->GetName() == m_SoloSceneName) {
                m_Hierarchy->ClearHiddenObjects();
            } else {
                Log::Info("[Mediator] Solo target '{}' is not the edited scene "
                          "'{}'; hierarchy keeps its scene",
                          m_SoloSceneName,
                          scene ? scene->GetName() : "<none>");
            }
        }

        Log::Info("[Mediator] Solo mode {} for scene '{}'",
                  m_SoloActive ? "activated" : "deactivated",
                  m_SoloSceneName);
    }

} // namespace Engine
#pragma once

/**
 * @file SceneManagerPanel.h
 * @brief 场景管理器面板 — 工业级场景可视化编辑/调试面板
 */

#include "Engine/Types.h"
#include "Engine/Core/Scene/SceneContext.h"
#include "Engine/Core/Scene/SceneTypes.h"
#include "Engine/Core/Scene/SceneManager.h"
#include "Engine/Core/Level/Level.h"
#include "Engine/Editor/EditorSceneGroupTools.h"
#include <string>
#include <vector>
#include <memory>
#include <functional>
#include <unordered_map>
#include <atomic>

namespace Engine {

    // ============================================================
    // 场景管理器面板
    // ============================================================
    class SceneManagerPanel {
    public:
        SceneManagerPanel();
        ~SceneManagerPanel() = default;

        SceneManagerPanel(const SceneManagerPanel&) = delete;
        SceneManagerPanel& operator=(const SceneManagerPanel&) = delete;

        void OnImGui();
        void SetVisible(bool visible) { m_Visible = visible; }
        bool IsVisible() const { return m_Visible; }
        void ToggleVisibility() { m_Visible = !m_Visible; }

        /// Callback receives the switched scene-group name.
        using SceneSwitchCallback = std::function<void(const std::string& sceneName)>;
        void SetSceneSwitchCallback(SceneSwitchCallback cb) { m_OnSceneSwitch = std::move(cb); }

        /// Path used when persisting the scene group list.
        void SetConfigPath(std::string path) { m_ConfigPath = std::move(path); }
        const std::string& GetConfigPath() const { return m_ConfigPath; }

        /// Loads a group from SceneManager into the edit state. Fails closed
        /// when the group does not exist (edit state left untouched).
        bool LoadSceneGroupToEdit(const std::string& groupName);

        /// Validates the edit state, inserts/replaces/renames the group in
        /// SceneManager and persists the list to m_ConfigPath. Rolls back the
        /// in-memory group list if persisting fails.
        bool SaveCurrentGroup();

        /// Deletes the group from SceneManager and persists the list.
        bool DeleteGroup(const std::string& groupName);

        /// Search + streaming/normal filter used by the sidebar list.
        bool PassesFilter(const std::string& name) const;
        void SetGroupFilterSettings(const std::string& query,
                                    bool showStreaming = true,
                                    bool showNormal = true);

        const SceneGroupEditState& GetEditState() const { return m_EditState; }
        SceneGroupEditState& EditState() { return m_EditState; }
        bool IsEditing() const { return m_IsEditing; }
        bool IsGroupDirty() const { return m_GroupDirty; }
        const std::string& GetStatusMessage() const { return m_StatusMessage; }
        bool LastOperationSucceeded() const { return m_LastOperationOk; }

        /// Registers a new scene level in SceneManager; rejects duplicates,
        /// invalid identifiers and uninitialized SceneManager.
        bool CreateSceneLevel(const std::string& name,
                              std::string* outError = nullptr);

        /// Invokes the scene-switch callback for a valid group, or falls back
        /// to SceneManager group loading when no callback is installed.
        void QuickSwitchToGroup(const std::string& groupName);
        void SyncBuildSettings();

    private:
        void DrawToolbar();
        void DrawGroupSidebar();
        void DrawMainArea();
        void DrawSceneListEditor();
        void DrawSceneEntryRow(SceneGroupEntry& entry, int index);
        void DrawRuntimeMonitor();
        void DrawRuntimeSceneRow(const std::string& sceneName, Level* level);
        void DrawLifecycleStateTag(LevelState state);
        void DrawPerformancePanel();
        void DrawQuickTools();
        void DrawValidationPanel();
        void DrawFooter();
        void CreateNewSceneLevelDialog();
        void SetStatus(bool ok, const std::string& message);
        void RefreshSelectedGroupIndex();

        bool                    m_Visible = true;
        int                     m_SelectedGroupIndex = -1;
        SceneGroupEditState     m_EditState;
        std::string             m_OriginalGroupName;
        bool                    m_IsEditing = false;
        bool                    m_GroupDirty = false;

        std::string             m_ConfigPath = "assets/scenes/scene_groups.json";
        std::string             m_StatusMessage;
        bool                    m_LastOperationOk = true;
        int                     m_PendingEntryDelete = -1;

        char                    m_SearchBuffer[256] = {};
        bool                    m_FilterStreaming    = true;
        bool                    m_FilterNormal       = true;
        float                   m_MonitorRefreshTimer = 0.0f;
        float                   m_LeftPanelWidth = 220.0f;
        bool                    m_ShowValidation  = false;
        bool                    m_ShowPerformance = true;
        SceneSwitchCallback     m_OnSceneSwitch;
        std::vector<SceneLoadProfile> m_CachedProfiles;
        bool                    m_ShowNewSceneDialog = false;
        bool                    m_RequestOpenNewScene = false;
        std::string             m_DialogMessage;
        char                    m_NewSceneName[128] = {};
    };

} // namespace Engine
#include "Engine/Editor/SceneManagerPanel.h"
#include "Engine/Core/Scene/SceneManager.h"
#include "Engine/Core/Level/LevelManager.h"
#include "Engine/Core/Log.h"
#include "Engine/Editor/IconsFontAwesome6.h"

#include <imgui.h>
#include <imgui_internal.h>
#include "misc/cpp/imgui_stdlib.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Engine {

    SceneManagerPanel::SceneManagerPanel() = default;

    void SceneManagerPanel::SetStatus(bool ok, const std::string& message) {
        m_LastOperationOk = ok;
        m_StatusMessage = message;
        if (ok)
            Log::Info("[SceneManagerPanel] {}", message);
        else
            Log::Warn("[SceneManagerPanel] {}", message);
    }

    void SceneManagerPanel::SetGroupFilterSettings(const std::string& query,
                                                   bool showStreaming,
                                                   bool showNormal) {
        std::strncpy(m_SearchBuffer, query.c_str(), sizeof(m_SearchBuffer) - 1);
        m_SearchBuffer[sizeof(m_SearchBuffer) - 1] = '\0';
        m_FilterStreaming = showStreaming;
        m_FilterNormal = showNormal;
    }

    void SceneManagerPanel::RefreshSelectedGroupIndex() {
        m_SelectedGroupIndex = -1;
        if (!m_IsEditing || m_OriginalGroupName.empty()) return;
        const auto& groups = SceneManager::GetSceneGroups();
        for (int i = 0; i < static_cast<int>(groups.size()); ++i) {
            if (groups[i].groupName == m_OriginalGroupName) {
                m_SelectedGroupIndex = i;
                return;
            }
        }
    }

    bool SceneManagerPanel::LoadSceneGroupToEdit(const std::string& groupName) {
        const auto& groups = SceneManager::GetSceneGroups();
        for (int i = 0; i < static_cast<int>(groups.size()); ++i) {
            if (groups[i].groupName != groupName) continue;
            m_EditState = MakeSceneGroupEditState(groups[i]);
            m_OriginalGroupName = groups[i].groupName;
            m_SelectedGroupIndex = i;
            m_IsEditing = true;
            m_GroupDirty = false;
            return true;
        }
        return false;
    }

    bool SceneManagerPanel::SaveCurrentGroup() {
        if (!m_IsEditing) {
            SetStatus(false, "No scene group selected for editing.");
            return false;
        }
        SceneGroup group;
        std::string error;
        if (!BuildSceneGroupFromEditState(m_EditState, group, &error)) {
            SetStatus(false, "Invalid scene group: " + error);
            return false;
        }
        const std::vector<SceneGroup> previousGroups =
            SceneManager::GetSceneGroups();
        bool applied = false;
        if (m_OriginalGroupName.empty()) {
            for (const SceneGroup& existing : previousGroups) {
                if (existing.groupName == group.groupName) {
                    SetStatus(false, "Scene group already exists: " +
                                         group.groupName);
                    return false;
                }
            }
            applied = SceneManager::UpsertSceneGroup(group, &error);
        } else {
            applied = SceneManager::ReplaceSceneGroup(
                m_OriginalGroupName, group, &error);
        }
        if (!applied) {
            SetStatus(false, "Failed to apply scene group: " + error);
            return false;
        }
        if (!SceneManager::SaveGroupConfig(m_ConfigPath)) {
            SceneGroupConfig previous;
            previous.groups = previousGroups;
            SceneManager::LoadGroupConfigFromString(previous.ToJson());
            SetStatus(false, "Failed to save scene group config: " +
                                 m_ConfigPath);
            return false;
        }
        m_EditState = MakeSceneGroupEditState(group);
        m_OriginalGroupName = group.groupName;
        m_GroupDirty = false;
        RefreshSelectedGroupIndex();
        SetStatus(true, "Saved scene group '" + group.groupName + "'.");
        return true;
    }

    bool SceneManagerPanel::DeleteGroup(const std::string& groupName) {
        if (groupName.empty()) {
            SetStatus(false, "Cannot delete an unnamed scene group.");
            return false;
        }
        const std::vector<SceneGroup> previousGroups =
            SceneManager::GetSceneGroups();
        if (!SceneManager::DeleteSceneGroup(groupName)) {
            SetStatus(false, "Scene group not found: " + groupName);
            return false;
        }
        if (!SceneManager::SaveGroupConfig(m_ConfigPath)) {
            SceneGroupConfig previous;
            previous.groups = previousGroups;
            SceneManager::LoadGroupConfigFromString(previous.ToJson());
            SetStatus(false, "Failed to save scene group config: " +
                                 m_ConfigPath);
            return false;
        }
        if (m_IsEditing && m_OriginalGroupName == groupName) {
            m_EditState = SceneGroupEditState{};
            m_OriginalGroupName.clear();
            m_IsEditing = false;
            m_GroupDirty = false;
        }
        RefreshSelectedGroupIndex();
        SetStatus(true, "Deleted scene group '" + groupName + "'.");
        return true;
    }

    bool SceneManagerPanel::PassesFilter(const std::string& name) const {
        const auto& groups = SceneManager::GetSceneGroups();
        const SceneGroup* group = nullptr;
        for (const SceneGroup& candidate : groups) {
            if (candidate.groupName == name) {
                group = &candidate;
                break;
            }
        }
        if (!group) return false;
        if (group->isStreaming && !m_FilterStreaming) return false;
        if (!group->isStreaming && !m_FilterNormal) return false;
        return SceneGroupMatchesSearch(*group, m_SearchBuffer);
    }

    bool SceneManagerPanel::CreateSceneLevel(const std::string& rawName,
                                             std::string* outError) {
        auto fail = [&](const std::string& message) {
            if (outError) *outError = message;
            return false;
        };
        if (!SceneManager::IsInitialized())
            return fail("SceneManager is not initialized");
        const std::string name = SceneGroupToolsDetail::Trim(rawName);
        std::string error;
        if (!IsValidSceneIdentifier(name, &error)) return fail(error);
        if (SceneManager::FindLevel(name) != nullptr)
            return fail("scene level already exists: " + name);
        LevelInfo info;
        info.name = name;
        info.filePath = "assets/scenes/" + name + ".scene";
        info.category = LevelCategory::Main;
        info.description = "Created in Scene Manager";
        SceneManager::RegisterLevel(info);
        if (SceneManager::FindLevel(name) == nullptr)
            return fail("failed to register scene level: " + name);
        SetStatus(true, "Created scene level '" + name + "'.");
        return true;
    }

    void SceneManagerPanel::QuickSwitchToGroup(const std::string& groupName) {
        bool found = false;
        const auto& groups = SceneManager::GetSceneGroups();
        for (const SceneGroup& group : groups) {
            if (group.groupName == groupName) {
                found = true;
                break;
            }
        }
        if (!found) {
            SetStatus(false, "Scene group not found: " + groupName);
            return;
        }
        if (m_OnSceneSwitch) {
            m_OnSceneSwitch(groupName);
            SetStatus(true, "Switching to scene group '" + groupName + "'.");
            return;
        }
        if (!SceneManager::IsInitialized()) {
            SetStatus(false, "SceneManager is not initialized.");
            return;
        }
        SceneManager::LoadSceneGroupAsync(groupName, SceneContext{},
                                          [](SceneManagerError) {});
        SetStatus(true, "Loading scene group '" + groupName + "'.");
    }

    void SceneManagerPanel::SyncBuildSettings() {
        if (SceneManager::SaveGroupConfig(m_ConfigPath))
            SetStatus(true, "Build settings synced to " + m_ConfigPath);
        else
            SetStatus(false, "Failed to sync build settings: " + m_ConfigPath);
    }

    void SceneManagerPanel::OnImGui() {
        if (!m_Visible) return;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        if (!ImGui::Begin("Scene Manager", &m_Visible,
                          ImGuiWindowFlags_NoCollapse)) {
            ImGui::End();
            ImGui::PopStyleVar();
            return;
        }

        m_CachedProfiles = SceneManager::GetLoadProfiles();

        DrawToolbar();

        if (ImGui::BeginTable("ManagerLayout", 2,
                              ImGuiTableFlags_Resizable |
                                  ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableSetupColumn("GroupList",
                                    ImGuiTableColumnFlags_WidthFixed, 250.0f);
            ImGui::TableSetupColumn("Editor",
                                    ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableNextRow();

            ImGui::TableSetColumnIndex(0);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 8));
            ImGui::BeginChild("GroupSidebar", ImVec2(0, -28), false);
            DrawGroupSidebar();
            ImGui::EndChild();
            ImGui::PopStyleVar();

            ImGui::TableSetColumnIndex(1);
            ImGui::BeginChild("MainArea", ImVec2(0, -28), false);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 10));
            DrawMainArea();
            ImGui::PopStyleVar();
            ImGui::EndChild();

            ImGui::EndTable();
        }

        if (m_RequestOpenNewScene) {
            ImGui::OpenPopup("New Scene Level");
            m_RequestOpenNewScene = false;
        }
        CreateNewSceneLevelDialog();
        DrawFooter();
        ImGui::End();
        ImGui::PopStyleVar();
    }

    void SceneManagerPanel::DrawToolbar() {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.12f, 0.12f, 0.12f, 1.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 6));
        ImGui::BeginChild("ManagerToolbar", ImVec2(0, 36), false,
                          ImGuiWindowFlags_NoScrollbar);

        if (ImGui::Button(ICON_FA_PLUS " New Group")) {
            m_EditState = SceneGroupEditState{};
            m_EditState.groupName = "NewGroup";
            m_OriginalGroupName.clear();
            m_IsEditing = true;
            m_GroupDirty = true;
            m_SelectedGroupIndex = -1;
        }

        ImGui::SameLine();
        if (ImGui::Button(ICON_FA_PLUS " New Scene")) {
            m_DialogMessage.clear();
            m_NewSceneName[0] = '\0';
            m_ShowNewSceneDialog = true;
            m_RequestOpenNewScene = true;
        }

        ImGui::SameLine();
        ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
        ImGui::SameLine();
        if (ImGui::Button(ICON_FA_GEAR " Sync Build Settings"))
            SyncBuildSettings();

        ImGui::SameLine();
        ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
        ImGui::SameLine();
        ImGui::Checkbox("Perf", &m_ShowPerformance);
        ImGui::SameLine();
        ImGui::Checkbox("Validate", &m_ShowValidation);

        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        ImGui::Separator();
    }

    void SceneManagerPanel::DrawGroupSidebar() {
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint("##GroupSearch", "Search groups...",
                                 m_SearchBuffer, sizeof(m_SearchBuffer));
        ImGui::Checkbox("Streaming", &m_FilterStreaming);
        ImGui::SameLine();
        ImGui::Checkbox("Normal", &m_FilterNormal);
        ImGui::Separator();

        const auto& groups = SceneManager::GetSceneGroups();
        if (groups.empty()) {
            ImGui::TextDisabled("No groups found.");
            if (ImGui::Button("Load Config")) {
                if (SceneManager::LoadGroupConfig(m_ConfigPath)) {
                    m_IsEditing = false;
                    m_EditState = SceneGroupEditState{};
                    m_OriginalGroupName.clear();
                    m_GroupDirty = false;
                    m_SelectedGroupIndex = -1;
                    SetStatus(true, "Loaded scene groups from " + m_ConfigPath);
                } else {
                    SetStatus(false, "Failed to load scene groups from " +
                                         m_ConfigPath);
                }
            }
            return;
        }

        for (int i = 0; i < static_cast<int>(groups.size()); ++i) {
            const SceneGroup& group = groups[i];
            if (!PassesFilter(group.groupName)) continue;
            const bool selected = (i == m_SelectedGroupIndex);
            const char* icon = group.isStreaming ? ICON_FA_WATER
                                                 : ICON_FA_BOXES_STACK;
            ImGui::PushID(i);
            const std::string label =
                std::string(icon) + " " + group.groupName;
            if (ImGui::Selectable(label.c_str(), selected,
                                  ImGuiSelectableFlags_SpanAvailWidth,
                                  ImVec2(0, 24))) {
                LoadSceneGroupToEdit(group.groupName);
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SameLine(ImGui::GetWindowWidth() - 30);
                ImGui::PushStyleColor(ImGuiCol_Button,
                                      ImVec4(0.2f, 0.6f, 0.2f, 0.8f));
                if (ImGui::Button(ICON_FA_PLAY, ImVec2(20, 20)))
                    QuickSwitchToGroup(group.groupName);
                ImGui::PopStyleColor();
            }
            ImGui::PopID();
        }
    }

    void SceneManagerPanel::DrawMainArea() {
        if (!m_IsEditing) {
            ImGui::TextDisabled(
                "Select or create a Scene Group to edit properties.");
            ImGui::Spacing();
            DrawRuntimeMonitor();
            if (m_ShowPerformance) DrawPerformancePanel();
            DrawQuickTools();
            if (m_ShowValidation) DrawValidationPanel();
            return;
        }

        ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.5f, 1.0f),
                           ICON_FA_PEN_TO_SQUARE " Group Properties");
        ImGui::Separator();
        ImGui::Spacing();

        bool changed = false;
        if (ImGui::BeginTable("GroupProps", 2,
                              ImGuiTableFlags_BordersInnerV |
                                  ImGuiTableFlags_Resizable)) {
            ImGui::TableSetupColumn("Label",
                                    ImGuiTableColumnFlags_WidthFixed, 120.0f);
            ImGui::TableSetupColumn("Value",
                                    ImGuiTableColumnFlags_WidthStretch);

            auto stringRow = [&](const char* label, std::string& value) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::TextUnformatted(label);
                ImGui::TableSetColumnIndex(1);
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::InputText(label, &value)) changed = true;
            };

            stringRow("Group Name", m_EditState.groupName);
            stringRow("Master Scene", m_EditState.masterScene);
            stringRow("Description", m_EditState.description);

            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::Text("Streaming");
            ImGui::TableSetColumnIndex(1);
            if (ImGui::Checkbox("##Streaming", &m_EditState.isStreaming))
                changed = true;

            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::Text("Bounding Radius");
            ImGui::TableSetColumnIndex(1);
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::DragFloat("##Radius", &m_EditState.boundingRadius,
                                 1.0f, 0.0f, 10000.0f))
                changed = true;

            ImGui::EndTable();
        }
        if (changed) m_GroupDirty = true;

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        DrawSceneListEditor();

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        if (ImGui::Button(ICON_FA_FLOPPY_DISK " Apply Changes",
                          ImVec2(150, 30))) {
            SaveCurrentGroup();
        }
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button,
                              ImVec4(0.8f, 0.2f, 0.2f, 1.0f));
        if (ImGui::Button(ICON_FA_TRASH " Delete Group", ImVec2(130, 30))) {
            DeleteGroup(m_OriginalGroupName.empty() ? m_EditState.groupName
                                                    : m_OriginalGroupName);
        }
        ImGui::PopStyleColor();
        if (m_GroupDirty) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f),
                               "* Unsaved changes");
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        DrawRuntimeMonitor();
        if (m_ShowPerformance) DrawPerformancePanel();
        DrawQuickTools();
        if (m_ShowValidation) DrawValidationPanel();
    }

    void SceneManagerPanel::DrawSceneListEditor() {
        m_PendingEntryDelete = -1;
        ImGui::TextColored(ImVec4(0.5f, 0.8f, 1.0f, 1.0f),
                           ICON_FA_LIST " Sub-Scenes");
        if (ImGui::Button(ICON_FA_PLUS " Add Sub-Scene")) {
            SceneGroupEntry entry;
            entry.sceneName = "NewScene";
            entry.required = true;
            entry.loadAsync = true;
            entry.loadPriority = 50;
            m_EditState.entries.push_back(std::move(entry));
            m_GroupDirty = true;
        }
        if (ImGui::BeginTable("SubScenesTable", 5,
                              ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_Resizable)) {
            ImGui::TableSetupColumn("Scene Name",
                                    ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Required",
                                    ImGuiTableColumnFlags_WidthFixed, 60);
            ImGui::TableSetupColumn("Async",
                                    ImGuiTableColumnFlags_WidthFixed, 50);
            ImGui::TableSetupColumn("Priority",
                                    ImGuiTableColumnFlags_WidthFixed, 80);
            ImGui::TableSetupColumn("Act",
                                    ImGuiTableColumnFlags_WidthFixed, 40);
            ImGui::TableHeadersRow();
            for (int i = 0; i < static_cast<int>(m_EditState.entries.size());
                 ++i) {
                DrawSceneEntryRow(m_EditState.entries[i], i);
            }
            ImGui::EndTable();
        }
        if (m_PendingEntryDelete >= 0 &&
            m_PendingEntryDelete <
                static_cast<int>(m_EditState.entries.size())) {
            m_EditState.entries.erase(m_EditState.entries.begin() +
                                      m_PendingEntryDelete);
            m_GroupDirty = true;
        }
        m_PendingEntryDelete = -1;
    }

    void SceneManagerPanel::DrawSceneEntryRow(SceneGroupEntry& entry, int index) {
        ImGui::PushID(index);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::InputText("##Name", &entry.sceneName)) m_GroupDirty = true;
        ImGui::TableNextColumn();
        if (ImGui::Checkbox("##Req", &entry.required)) m_GroupDirty = true;
        ImGui::TableNextColumn();
        if (ImGui::Checkbox("##Async", &entry.loadAsync)) m_GroupDirty = true;
        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::DragInt("##Pri", &entry.loadPriority, 1, 0, 100))
            m_GroupDirty = true;
        ImGui::TableNextColumn();
        ImGui::PushStyleColor(ImGuiCol_Button,
                              ImVec4(0.8f, 0.2f, 0.2f, 1.0f));
        if (ImGui::Button(ICON_FA_TRASH)) m_PendingEntryDelete = index;
        ImGui::PopStyleColor();
        ImGui::PopID();
    }

    void SceneManagerPanel::DrawRuntimeMonitor() {
        if (!ImGui::CollapsingHeader("Runtime Monitor")) return;
        if (SceneManager::IsLoading()) {
            ImGui::Text("Loading: %s",
                        SceneManager::GetCurrentLoadingScene().c_str());
            ImGui::ProgressBar(SceneManager::GetLoadProgress(),
                               ImVec2(-FLT_MIN, 0));
        } else {
            ImGui::TextDisabled("Loading: idle");
        }
        ImGui::Text("Loaded scenes: %d | Additive: %d",
                    static_cast<int>(SceneManager::GetLoadedSceneNames().size()),
                    static_cast<int>(SceneManager::GetAdditiveLevels().size()));
        const auto& levels = SceneManager::GetLevelManager().GetAllLevels();
        if (levels.empty()) {
            ImGui::TextDisabled("No registered scene levels.");
            return;
        }
        if (ImGui::BeginTable("RuntimeScenes", 3,
                              ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("Scene",
                                    ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("State",
                                    ImGuiTableColumnFlags_WidthFixed, 100);
            ImGui::TableSetupColumn("Info",
                                    ImGuiTableColumnFlags_WidthFixed, 120);
            ImGui::TableHeadersRow();
            for (const auto& entry : levels)
                DrawRuntimeSceneRow(entry.first, entry.second.get());
            ImGui::EndTable();
        }
    }

    void SceneManagerPanel::DrawRuntimeSceneRow(const std::string& sceneName,
                                                Level* level) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(sceneName.c_str());
        ImGui::TableNextColumn();
        DrawLifecycleStateTag(level ? level->GetState()
                                    : LevelState::Unloaded);
        ImGui::TableNextColumn();
        if (level && level->GetState() == LevelState::Loading)
            ImGui::Text("%.0f%%", level->GetLoadProgress() * 100.0f);
        else if (level)
            ImGui::TextDisabled("prio %d", level->GetInfo().loadPriority);
    }

    void SceneManagerPanel::DrawLifecycleStateTag(LevelState state) {
        ImVec4 color(0.7f, 0.7f, 0.7f, 1.0f);
        switch (state) {
            case LevelState::Active:
                color = ImVec4(0.3f, 0.9f, 0.4f, 1.0f);
                break;
            case LevelState::Loaded:
                color = ImVec4(0.4f, 0.8f, 1.0f, 1.0f);
                break;
            case LevelState::Loading:
            case LevelState::Activating:
            case LevelState::Deactivating:
                color = ImVec4(1.0f, 0.8f, 0.3f, 1.0f);
                break;
            case LevelState::Unloading:
                color = ImVec4(1.0f, 0.55f, 0.2f, 1.0f);
                break;
            case LevelState::Failed:
                color = ImVec4(1.0f, 0.3f, 0.3f, 1.0f);
                break;
            default:
                break;
        }
        ImGui::TextColored(color, "%s", LevelStateToString(state));
    }

    void SceneManagerPanel::DrawPerformancePanel() {
        if (!ImGui::CollapsingHeader("Load Performance",
                                     ImGuiTreeNodeFlags_DefaultOpen))
            return;
        ImGui::Text("Average (last 5): %.2f ms | Samples: %zu",
                    SceneManager::GetAverageLoadTimeMs(5),
                    m_CachedProfiles.size());
        if (ImGui::Button("Clear Profiles")) {
            SceneManager::ClearLoadProfiles();
            m_CachedProfiles.clear();
            SetStatus(true, "Cleared load profiles.");
        }
        if (m_CachedProfiles.empty()) {
            ImGui::TextDisabled("No load samples recorded.");
            return;
        }
        if (ImGui::BeginTable("LoadProfiles", 4,
                              ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
            ImGui::TableSetupColumn("Scene",
                                    ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Total ms",
                                    ImGuiTableColumnFlags_WidthFixed, 90);
            ImGui::TableSetupColumn("Objects",
                                    ImGuiTableColumnFlags_WidthFixed, 80);
            ImGui::TableSetupColumn("Result",
                                    ImGuiTableColumnFlags_WidthFixed, 60);
            ImGui::TableHeadersRow();
            const int count = static_cast<int>(m_CachedProfiles.size());
            const int first = (std::max)(0, count - 8);
            for (int i = count - 1; i >= first; --i) {
                const SceneLoadProfile& profile = m_CachedProfiles[i];
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(profile.sceneName.c_str());
                ImGui::TableNextColumn();
                ImGui::Text("%.2f", profile.totalTimeMs);
                ImGui::TableNextColumn();
                ImGui::Text("%zu", profile.objectCount);
                ImGui::TableNextColumn();
                ImGui::TextColored(profile.success
                                       ? ImVec4(0.3f, 0.9f, 0.4f, 1.0f)
                                       : ImVec4(1.0f, 0.3f, 0.3f, 1.0f),
                                   "%s", profile.success ? "OK" : "FAIL");
            }
            ImGui::EndTable();
        }
    }

    void SceneManagerPanel::DrawQuickTools() {
        if (!ImGui::CollapsingHeader("Quick Tools")) return;
        if (ImGui::Button("Reload Config")) {
            if (SceneManager::LoadGroupConfig(m_ConfigPath)) {
                m_IsEditing = false;
                m_EditState = SceneGroupEditState{};
                m_OriginalGroupName.clear();
                m_GroupDirty = false;
                m_SelectedGroupIndex = -1;
                SetStatus(true, "Reloaded scene groups from " + m_ConfigPath);
            } else {
                SetStatus(false,
                           "Failed to load scene groups from " + m_ConfigPath);
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Save Config")) SyncBuildSettings();
        ImGui::SameLine();
        if (ImGui::Button("Validate Groups")) m_ShowValidation = true;
    }

    void SceneManagerPanel::DrawValidationPanel() {
        if (!ImGui::CollapsingHeader("Validation",
                                     ImGuiTreeNodeFlags_DefaultOpen))
            return;
        const auto& groups = SceneManager::GetSceneGroups();
        const auto issues = CollectSceneGroupIssues(groups);
        if (issues.empty()) {
            ImGui::TextColored(ImVec4(0.3f, 0.9f, 0.4f, 1.0f),
                               "All %zu scene group(s) valid.", groups.size());
            return;
        }
        ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f),
                           "%zu validation issue(s):", issues.size());
        for (const auto& issue : issues)
            ImGui::BulletText("%s: %s", issue.groupName.c_str(),
                              issue.message.c_str());
    }

    void SceneManagerPanel::CreateNewSceneLevelDialog() {
        if (!m_ShowNewSceneDialog) return;
        if (ImGui::BeginPopupModal("New Scene Level", &m_ShowNewSceneDialog,
                                   ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("Register a new scene level with SceneManager.");
            ImGui::InputText("Scene Name", m_NewSceneName,
                             sizeof(m_NewSceneName));
            if (!m_DialogMessage.empty())
                ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s",
                                   m_DialogMessage.c_str());
            if (ImGui::Button(ICON_FA_PLUS " Create", ImVec2(120, 0))) {
                std::string error;
                if (CreateSceneLevel(m_NewSceneName, &error)) {
                    m_DialogMessage.clear();
                    m_ShowNewSceneDialog = false;
                    ImGui::CloseCurrentPopup();
                } else {
                    m_DialogMessage = error;
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(120, 0))) {
                m_DialogMessage.clear();
                m_ShowNewSceneDialog = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }

    void SceneManagerPanel::DrawFooter() {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.12f, 0.12f, 0.12f, 1.0f));
        ImGui::BeginChild("ManagerFooter", ImVec2(0, 24), false);
        ImGui::SetCursorPos(ImVec2(10, 4));

        if (SceneManager::IsLoading()) {
            ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "Loading: %s",
                               SceneManager::GetCurrentLoadingScene().c_str());
        } else if (!m_StatusMessage.empty()) {
            ImGui::TextColored(
                m_LastOperationOk ? ImVec4(0.4f, 0.9f, 0.4f, 1.0f)
                                  : ImVec4(1.0f, 0.4f, 0.4f, 1.0f),
                "%s", m_StatusMessage.c_str());
        } else {
            ImGui::TextDisabled("Status: Ready");
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

} // namespace Engine

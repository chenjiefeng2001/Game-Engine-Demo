#include "Engine/Editor/SceneViewerPanel.h"
#include "Engine/Editor/EditorSceneViewerTools.h"
#include "Engine/Core/Scene/SceneManager.h"
#include "Engine/Core/Scene/SceneContext.h"
#include "Engine/Core/Scene/SceneTypes.h"
#include "Engine/Core/Level/Level.h"
#include "Engine/Core/Level/LevelManager.h"
#include "Engine/Editor/EditorCamera.h"
#include "Engine/Editor/EventBus.h"
#include "Engine/Core/Log.h"
#include "Engine/Editor/IconsFontAwesome6.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <cstring>

#define GLM_ENABLE_EXPERIMENTAL
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <string>

namespace Engine {

    // ── 工业级场景颜色与分类映射 ──
    const Vec4 SceneViewerPanel::k_SceneColors[8] = {
        Vec4(0.2f, 0.8f, 0.2f, 0.6f),  // Persistent (Green)
        Vec4(0.2f, 0.6f, 1.0f, 0.6f),  // Main (Blue)
        Vec4(1.0f, 0.6f, 0.2f, 0.6f),  // Streaming (Orange)
        Vec4(0.8f, 0.2f, 0.8f, 0.6f),  // UI/Cinematic (Purple)
        Vec4(1.0f, 0.8f, 0.2f, 0.6f),  // Yellow 
        Vec4(0.8f, 0.3f, 0.3f, 0.6f),  // Debug (Red)
        Vec4(0.5f, 0.5f, 0.5f, 0.6f),  // Gray
        Vec4(0.8f, 0.8f, 0.8f, 0.6f),  // White
    };

    SceneViewerPanel::SceneViewerPanel() {
        m_SearchBuffer[0] = '\0';
    }

    // ═══════════════════════════════════════════════════════════════
    // 1. 数据刷新：丢弃字符串匹配，使用强类型元数据
    // ═══════════════════════════════════════════════════════════════
    void SceneViewerPanel::RefreshSceneData() {
        m_SceneEntries.clear();
        m_OverlayCache.clear();
        
        auto loadedNames = SceneManager::GetLoadedSceneNames();
        auto additiveLevels = SceneManager::GetAdditiveLevels();
        for (auto* lvl : additiveLevels) {
            if (lvl && std::find(loadedNames.begin(), loadedNames.end(), lvl->GetName()) == loadedNames.end()) {
                loadedNames.push_back(lvl->GetName());
            }
        }

        if (loadedNames.empty()) return;
        const auto& profiles = SceneManager::GetLoadProfiles();

        for (const auto& name : loadedNames) {
            Level* level = SceneManager::FindLevel(name);
            if (!level) continue;

            SceneViewerEntry entry;
            entry.level = level;
            entry.displayName = name;
            
            // 【核心修复】：真正的场景可见性状态获取
            entry.visible = level->HasScene() ? level->GetScene()->IsVisible() : false;
            entry.solo = (m_SoloModeActive && m_SoloSceneName == name);

            if (level->HasScene()) {
                Scene* scene = level->GetScene();
                entry.objectCount = (uint32)scene->GetTotalObjectCount();
                
                AABB sceneBounds;
                for (const auto& obj : scene->GetObjects()) {
                    if (!obj || !obj->IsActive()) continue;
                    Vec3 pos = obj->GetTransform().GetPosition();
                    sceneBounds.Expand(pos);
                    sceneBounds.Expand(pos + Vec3(0.5f, 0.5f, 0.5f));
                    sceneBounds.Expand(pos - Vec3(0.5f, 0.5f, 0.5f));
                }
                entry.bounds = sceneBounds;
                entry.center = sceneBounds.Center();
            }

            for (const auto& profile : profiles) {
                if (profile.sceneName == name) {
                    entry.ioTimeMs = profile.ioTimeMs;
                    entry.deserializeTimeMs = profile.deserializeTimeMs;
                    entry.initTimeMs = profile.initTimeMs;
                    entry.totalTimeMs = profile.totalTimeMs;
                    break;
                }
            }

            const SceneCategoryGroup groupCat = CategorizeScene(name);
            m_SceneEntries[groupCat].push_back(entry);

            uint8 colorIdx = static_cast<uint8>(groupCat) % 8;
            m_OverlayCache.push_back({ entry.center, entry.bounds, k_SceneColors[colorIdx], name, 0.0f });
        }
    }

    void SceneViewerPanel::OnImGui() {
        if (!m_Visible) return;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        if (!ImGui::Begin("Scene Viewer", &m_Visible, ImGuiWindowFlags_NoCollapse)) {
            ImGui::End();
            ImGui::PopStyleVar();
            return;
        }

        m_RefreshTimer += ImGui::GetIO().DeltaTime;
        if (m_RefreshTimer > 0.5f || m_SceneEntries.empty()) {
            RefreshSceneData();
            m_RefreshTimer = 0.0f;
        }

        DrawToolbar();

        if (ImGui::BeginTable("ViewerLayout", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableSetupColumn("Hierarchy", ImGuiTableColumnFlags_WidthFixed, ImGui::GetWindowWidth() * 0.5f);
            ImGui::TableSetupColumn("Heatmap", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableNextRow();

            ImGui::TableSetColumnIndex(0);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 8));
            ImGui::BeginChild("HierarchyTree", ImVec2(0, 0), false);
            DrawHierarchyTree();
            ImGui::EndChild();
            ImGui::PopStyleVar();

            ImGui::TableSetColumnIndex(1);
            ImGui::BeginChild("HeatmapPanel", ImVec2(0, 0), false);
            if (m_ShowHeatmap) DrawHeatmapPanel();
            else {
                ImGui::SetCursorPos(ImVec2(10, 10));
                ImGui::TextDisabled("Heatmap disabled.");
            }
            ImGui::EndChild();

            ImGui::EndTable();
        }

        ImGui::End();
        ImGui::PopStyleVar();
    }

    // ═══════════════════════════════════════════════════════════════
    // 2. 工具栏与层级树
    // ═══════════════════════════════════════════════════════════════
    void SceneViewerPanel::DrawToolbar() {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.12f, 0.12f, 0.12f, 1.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 6));
        ImGui::BeginChild("ViewerToolbar", ImVec2(0, 36), false, ImGuiWindowFlags_NoScrollbar);

        ImGui::PushItemWidth(180.0f);
        ImGui::InputTextWithHint("##Search", ICON_FA_MAGNIFYING_GLASS " Search scenes...", m_SearchBuffer, sizeof(m_SearchBuffer));
        ImGui::PopItemWidth();

        ImGui::SameLine(); ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical); ImGui::SameLine();

        ImGui::Checkbox("Heatmap", &m_ShowHeatmap); ImGui::SameLine();
        ImGui::Checkbox("3D Bounds", &m_ShowBounds); ImGui::SameLine();
        ImGui::Checkbox("Distances", &m_ShowDistances); ImGui::SameLine();
        ImGui::Checkbox("Load Volumes", &m_ShowLoadingVolumes); ImGui::SameLine();

        float rightOffset = (std::max)(0.0f, ImGui::GetWindowWidth() - 150.0f);
        ImGui::SameLine(rightOffset);

        if (m_SoloModeActive) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.7f, 0.2f, 0.2f, 1.0f));
            if (ImGui::Button("Exit Solo Mode")) {
                m_SoloModeActive = false;
                m_SoloSceneName.clear();
                // 恢复所有场景可见性
                for (auto& name : SceneManager::GetLoadedSceneNames()) {
                    auto* lvl = SceneManager::FindLevel(name);
                    if (lvl && lvl->HasScene()) lvl->GetScene()->SetVisible(true);
                }
                RefreshSceneData();
            }
            ImGui::PopStyleColor();
        }

        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        ImGui::Separator();
    }

    void SceneViewerPanel::DrawHierarchyTree() {
        if (m_SceneEntries.empty()) {
            ImGui::TextDisabled("No scenes loaded.");
            return;
        }
        bool anyDisplayed = false;
        for (auto& [cat, entries] : m_SceneEntries) {
            if (entries.empty()) continue;
            size_t matched = 0;
            for (const auto& entry : entries) {
                if (SceneViewerNameMatchesSearch(entry.displayName,
                                                 m_SearchBuffer))
                    ++matched;
            }
            if (matched == 0) continue;
            anyDisplayed = true;
            DrawCategoryGroup(cat, entries);
        }
        if (!anyDisplayed)
            ImGui::TextDisabled("No scenes match the current filter.");
    }

    void SceneViewerPanel::DrawCategoryGroup(
        SceneCategoryGroup category,
        std::vector<SceneViewerEntry>& entries) {
        size_t matched = 0;
        for (const auto& entry : entries) {
            if (SceneViewerNameMatchesSearch(entry.displayName,
                                             m_SearchBuffer))
                ++matched;
        }
        if (matched == 0) return;
        const uint8 colorIdx = static_cast<uint8>(category) % 8;
        const Vec4& color = k_SceneColors[colorIdx];
        ImGui::PushStyleColor(ImGuiCol_Text,
                              ImVec4(color.x, color.y, color.z, 1.0f));
        char groupLabel[160];
        snprintf(groupLabel, sizeof(groupLabel), "%s (%zu)###cat_%d",
                 SceneCategoryGroupName(category), matched, (int)category);
        const bool treeOpen = ImGui::TreeNodeEx(
            groupLabel, ImGuiTreeNodeFlags_DefaultOpen |
                            ImGuiTreeNodeFlags_SpanAvailWidth);
        ImGui::PopStyleColor();
        if (!treeOpen) return;
        for (auto& entry : entries) {
            if (!SceneViewerNameMatchesSearch(entry.displayName,
                                              m_SearchBuffer))
                continue;
            DrawSceneEntry(entry);
        }
        ImGui::TreePop();
    }

    SceneCategoryGroup SceneViewerPanel::CategorizeScene(
        const std::string& name) const {
        if (Level* level = SceneManager::FindLevel(name))
            return MapLevelCategoryToViewerGroup(level->GetInfo().category);
        return GuessSceneCategoryFromName(name);
    }

    void SceneViewerPanel::DrawSceneEntry(SceneViewerEntry& entry) {
        bool isActive = (SceneManager::GetActiveSceneName() == entry.displayName);
        ImGui::PushID(entry.displayName.c_str());

        // 【核心修复】：真正的场景可见性控制
        bool isVisible = entry.visible;
        if (ImGui::Button(isVisible ? ICON_FA_EYE : ICON_FA_EYE_SLASH, ImVec2(24, 24))) {
            isVisible = !isVisible;
            entry.visible = isVisible;
            if (entry.level && entry.level->HasScene()) {
                entry.level->GetScene()->SetVisible(isVisible);
            }
        }
        ImGui::SameLine();

        const bool highlighted =
            m_HighlightedScenes.count(entry.displayName) > 0;
        ImVec4 textColor = isActive ? ImVec4(0.2f, 1.0f, 0.2f, 1.0f) : ImVec4(0.8f, 0.8f, 0.8f, 1.0f);
        if (highlighted) textColor = ImVec4(1.0f, 0.85f, 0.25f, 1.0f);
        if (!isVisible && !highlighted) textColor = ImVec4(0.4f, 0.4f, 0.4f, 1.0f);

        std::string displayLabel = entry.displayName;
        if (highlighted) displayLabel = "* " + displayLabel;
        ImGui::PushStyleColor(ImGuiCol_Text, textColor);
        const bool selected =
            ImGui::Selectable(displayLabel.c_str(), isActive,
                              ImGuiSelectableFlags_SpanAllColumns);
        ImGui::PopStyleColor();
        if (selected && m_OnSceneSelect)
            m_OnSceneSelect(entry.displayName);

        // 右键菜单
        if (ImGui::BeginPopupContextItem("SceneEntryContext")) {
            if (ImGui::MenuItem(ICON_FA_CROSSHAIRS " Focus Camera")) {
                FocusOnScene(entry.displayName);
            }
            if (ImGui::MenuItem(ICON_FA_EYE_SLASH " Solo Mode", nullptr, false, !m_SoloModeActive)) {
                m_SoloModeActive = true;
                m_SoloSceneName = entry.displayName;
                // 隐藏其他所有场景
                for (auto& name : SceneManager::GetLoadedSceneNames()) {
                    auto* lvl = SceneManager::FindLevel(name);
                    if (lvl && lvl->HasScene()) {
                        lvl->GetScene()->SetVisible(name == entry.displayName);
                    }
                }
            }
            ImGui::Separator();
            if (ImGui::MenuItem(ICON_FA_PLAY " Set Active")) {
                SceneManager::SwitchScene(entry.displayName, SceneContext{});
            }
            ImGui::EndPopup();
        }

        // 双击聚焦
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) {
            FocusOnScene(entry.displayName);
        }

        ImGui::PopID();
    }

    void SceneViewerPanel::DrawHeatmapPanel() {
        ImGui::TextColored(ImVec4(0.5f, 0.9f, 0.8f, 1.0f),
                           ICON_FA_EXCLAMATION_TRIANGLE " Runtime Resource Heatmap");
        ImGui::Separator();
        uint32 totalObjects = 0;
        double totalLoadMs = 0.0;
        size_t sceneCount = 0;
        for (const auto& [category, entries] : m_SceneEntries) {
            (void)category;
            for (const auto& entry : entries) {
                totalObjects += entry.objectCount;
                totalLoadMs += entry.totalTimeMs;
                if (entry.visible) ++sceneCount;
            }
        }
        ImGui::Text("Scenes: %zu visible | Objects: %u | Load time: %.2f ms",
                    sceneCount, totalObjects, totalLoadMs);
        ImGui::Separator();
        uint32 maxObjects = 1;
        for (const auto& [category, entries] : m_SceneEntries) {
            (void)category;
            for (const auto& entry : entries)
                maxObjects = (std::max)(maxObjects, entry.objectCount);
        }
        if (ImGui::BeginTable("SceneHeatmapTable", 5,
                              ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_Resizable)) {
            ImGui::TableSetupColumn("Scene",
                                    ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("State",
                                    ImGuiTableColumnFlags_WidthFixed, 80.0f);
            ImGui::TableSetupColumn("Objects",
                                    ImGuiTableColumnFlags_WidthFixed, 130.0f);
            ImGui::TableSetupColumn("Bounds",
                                    ImGuiTableColumnFlags_WidthFixed, 140.0f);
            ImGui::TableSetupColumn("Load ms",
                                    ImGuiTableColumnFlags_WidthFixed, 80.0f);
            ImGui::TableHeadersRow();
            for (const auto& [category, entries] : m_SceneEntries) {
                for (const auto& entry : entries) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImVec4 nameColor =
                        (category == SceneCategoryGroup::Debug)
                            ? ImVec4(1.0f, 0.45f, 0.45f, 1.0f)
                            : (entry.visible ? ImVec4(0.85f, 0.9f, 1.0f, 1.0f)
                                             : ImVec4(0.45f, 0.45f, 0.45f, 1.0f));
                    ImGui::TextColored(nameColor, "%s", entry.displayName.c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(entry.level
                                               ? entry.level->GetStateString()
                                               : "Editor");
                    ImGui::TableNextColumn();
                    const float ratio =
                        maxObjects > 0
                            ? static_cast<float>(entry.objectCount) /
                                  static_cast<float>(maxObjects)
                            : 0.0f;
                    char overlay[32];
                    snprintf(overlay, sizeof(overlay), "%u", entry.objectCount);
                    ImVec4 barColor =
                        ratio < 0.34f
                            ? ImVec4(0.25f, 0.75f, 0.35f, 0.8f)
                            : ratio < 0.67f
                                  ? ImVec4(0.85f, 0.7f, 0.2f, 0.8f)
                                  : ImVec4(0.85f, 0.3f, 0.25f, 0.8f);
                    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, barColor);
                    ImGui::ProgressBar(ratio, ImVec2(-FLT_MIN, 0),
                                       overlay);
                    ImGui::PopStyleColor();
                    ImGui::TableNextColumn();
                    if (entry.bounds.IsValid()) {
                        const Vec3 extent =
                            entry.bounds.max - entry.bounds.min;
                        ImGui::Text("%.1f x %.1f x %.1f", extent.x, extent.y,
                                    extent.z);
                    } else {
                        ImGui::TextDisabled("-");
                    }
                    ImGui::TableNextColumn();
                    ImGui::Text("%.2f", entry.totalTimeMs);
                }
            }
            ImGui::EndTable();
        }
    }

    // ═══════════════════════════════════════════════════════════════
    // 3. 真正的 3D 投射 Overlay (工业级空间 UI)
    // ═══════════════════════════════════════════════════════════════
    void SceneViewerPanel::OnOverlay(float32 dt, const EditorCamera* camera) {
        (void)dt;
        if (!m_Visible || m_OverlayCache.empty() || !camera ||
            (!m_ShowBounds && !m_ShowDistances && !m_ShowLoadingVolumes))
            return;

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const ImVec2 viewportMin = ImGui::GetWindowContentRegionMin();
        const ImVec2 viewportPos = ImGui::GetWindowPos();
        const ImVec2 vpOrigin(viewportMin.x + viewportPos.x,
                              viewportMin.y + viewportPos.y);
        const ImVec2 vpSize = ImGui::GetContentRegionAvail();
        if (vpSize.x <= 1.0f || vpSize.y <= 1.0f) return;

        Mat4 viewProj;
        std::memcpy(viewProj.data, camera->GetViewProjectionMatrixPtr(),
                    sizeof(float32) * 16);
        const Vec3 camPos = camera->GetPosition();
        const float boundsAlpha =
            std::clamp(m_BoundsOpacity, 0.0f, 1.0f);

        auto projectToScreen = [&](const Vec3& world, ImVec2& outScreen) {
            float localX = 0.0f;
            float localY = 0.0f;
            float clipW = 0.0f;
            if (!ProjectSceneViewerPoint(viewProj, world, vpSize.x, vpSize.y,
                                         localX, localY, clipW))
                return false;
            outScreen = ImVec2(vpOrigin.x + localX, vpOrigin.y + localY);
            return true;
        };
        const int edges[12][2] = {
            {0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6},
            {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
        auto drawBoxWireframe = [&](const AABB& bounds, ImU32 color,
                                    float thickness) {
            if (!bounds.IsValid()) return;
            const Vec3 corners[8] = {
                Vec3(bounds.min.x, bounds.min.y, bounds.min.z),
                Vec3(bounds.max.x, bounds.min.y, bounds.min.z),
                Vec3(bounds.max.x, bounds.max.y, bounds.min.z),
                Vec3(bounds.min.x, bounds.max.y, bounds.min.z),
                Vec3(bounds.min.x, bounds.min.y, bounds.max.z),
                Vec3(bounds.max.x, bounds.min.y, bounds.max.z),
                Vec3(bounds.max.x, bounds.max.y, bounds.max.z),
                Vec3(bounds.min.x, bounds.max.y, bounds.max.z)};
            ImVec2 projected[8];
            bool valid[8] = {};
            for (int i = 0; i < 8; ++i)
                valid[i] = projectToScreen(corners[i], projected[i]);
            for (const auto& edge : edges) {
                if (!valid[edge[0]] || !valid[edge[1]]) continue;
                drawList->AddLine(projected[edge[0]], projected[edge[1]],
                                  color, thickness);
            }
        };

        for (auto& cache : m_OverlayCache) {
            const Vec3 diff = cache.sceneCenter - camPos;
            cache.distance = std::sqrt(diff.x * diff.x + diff.y * diff.y +
                                       diff.z * diff.z);
            if (cache.distance > 1000.0f) continue;
            const bool highlighted =
                m_HighlightedScenes.count(cache.name) > 0;

            if (m_ShowBounds && cache.sceneBounds.IsValid()) {
                const ImVec4 line = highlighted
                                        ? ImVec4(1.0f, 0.85f, 0.25f, boundsAlpha)
                                        : ImVec4(cache.color.x, cache.color.y,
                                                 cache.color.z, boundsAlpha);
                drawBoxWireframe(
                    cache.sceneBounds,
                    ImGui::ColorConvertFloat4ToU32(line),
                    highlighted ? 2.0f : 1.4f);
            }
            if (m_ShowLoadingVolumes && cache.sceneBounds.IsValid()) {
                AABB inflated = cache.sceneBounds;
                inflated.min.x -= 2.0f;
                inflated.min.y -= 2.0f;
                inflated.min.z -= 2.0f;
                inflated.max.x += 2.0f;
                inflated.max.y += 2.0f;
                inflated.max.z += 2.0f;
                const ImVec4 volume(
                    highlighted ? 1.0f : cache.color.x,
                    highlighted ? 0.7f : cache.color.y,
                    highlighted ? 0.3f : cache.color.z,
                    (std::max)(0.12f, boundsAlpha * 0.6f));
                drawBoxWireframe(inflated,
                                 ImGui::ColorConvertFloat4ToU32(volume), 1.0f);
            }

            ImVec2 screenPos;
            if (!projectToScreen(cache.sceneCenter, screenPos)) continue;
            char label[160];
            if (m_ShowDistances)
                snprintf(label, sizeof(label), "%s\n%.1fm",
                         cache.name.c_str(), cache.distance);
            else
                snprintf(label, sizeof(label), "%s", cache.name.c_str());
            const ImVec2 textSize = ImGui::CalcTextSize(label);
            const ImVec2 textPos(screenPos.x - textSize.x * 0.5f,
                                 screenPos.y - textSize.y * 0.5f);
            const ImVec2 bgMin(textPos.x - 4.0f, textPos.y - 2.0f);
            const ImVec2 bgMax(textPos.x + textSize.x + 4.0f,
                               textPos.y + textSize.y + 2.0f);
            drawList->AddRectFilled(
                bgMin, bgMax,
                highlighted ? IM_COL32(72, 56, 16, 225)
                            : IM_COL32(20, 20, 20, 200),
                4.0f);
            if (highlighted)
                drawList->AddRect(bgMin, bgMax, IM_COL32(255, 215, 90, 230),
                                  4.0f, 0, 1.5f);
            const ImU32 textColor =
                highlighted
                    ? IM_COL32(255, 225, 130, 255)
                    : ImGui::ColorConvertFloat4ToU32(
                          ImVec4(cache.color.x, cache.color.y, cache.color.z,
                                 1.0f));
            drawList->AddText(textPos, textColor, label);
        }
    }

    void SceneViewerPanel::FocusOnScene(const std::string& sceneName) {
        if (m_OnFocusRequest) {
            for (const auto& cache : m_OverlayCache) {
                if (cache.name == sceneName) {
                    float radius = 50.0f; // 默认拉开 50 米距离
                    m_OnFocusRequest(cache.sceneCenter, radius);
                    
                    // 也可以通过 EventBus 直接通知 EditorCamera
                    // EventBus::Publish(CameraFocusEvent{ cache.sceneCenter, radius });
                    return;
                }
            }
        }
    }

    void SceneViewerPanel::SetEditorScene(Scene* scene) {
        // 清除现有缓存，注入外部编辑场景
        m_SceneEntries.clear();
        m_OverlayCache.clear();

        if (!scene) return;

        SceneViewerEntry entry;
        entry.level = nullptr;
        entry.displayName = scene->GetName();
        entry.visible = scene->IsVisible();
        entry.objectCount = (uint32)scene->GetTotalObjectCount();

        AABB sceneBounds;
        for (const auto& obj : scene->GetObjects()) {
            if (!obj || !obj->IsActive()) continue;
            Vec3 pos = obj->GetTransform().GetPosition();
            sceneBounds.Expand(pos);
            sceneBounds.Expand(pos + Vec3(0.5f, 0.5f, 0.5f));
            sceneBounds.Expand(pos - Vec3(0.5f, 0.5f, 0.5f));
        }
        entry.bounds = sceneBounds;
        entry.center = sceneBounds.Center();

        const SceneCategoryGroup category = CategorizeScene(entry.displayName);
        m_SceneEntries[category].push_back(entry);
        m_OverlayCache.push_back({entry.center, entry.bounds,
                                  k_SceneColors[static_cast<uint8>(category) % 8],
                                  entry.displayName, 0.0f});
    }

    void SceneViewerPanel::HighlightGroup(const std::string& groupName) {
        // 清除旧高亮
        m_HighlightedScenes.clear();

        // 将通过 SceneManager 获取的场景组中的所有场景加入高亮集
        for (const auto& group : SceneManager::GetSceneGroups()) {
            if (group.groupName == groupName) {
                m_HighlightedScenes.insert(group.masterScene);
                for (const auto& sub : group.subScenes) {
                    m_HighlightedScenes.insert(sub.sceneName);
                }
                break;
            }
        }
    }

    void SceneViewerPanel::HighlightScene(const std::string& sceneName) {
        m_HighlightedScenes.clear();
        if (!sceneName.empty()) m_HighlightedScenes.insert(sceneName);
    }

    void SceneViewerPanel::Refresh() {
        RefreshSceneData();
    }

    void SceneViewerPanel::ClearHighlights() {
        m_HighlightedScenes.clear();
    }

} // namespace Engine

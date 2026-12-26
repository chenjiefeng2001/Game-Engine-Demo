#include "Engine/SceneHierarchyPanel.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/SceneManager.h"
#include "Engine/Core/Level/Level.h"
#include "Engine/Core/Level/LevelManager.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshRendererComponent.h"
#include "Engine/Core/Log.h"
#include "Engine/Core/EventBus.h"
#include "Engine/Editor/IconsFontAwesome6.h"
#include "Engine/Editor/EditorHierarchyTools.h"
#include "Engine/Editor/UndoSystem.h"
#include <functional>

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <set>

namespace Engine {

    namespace {
        constexpr float kIndentWidth = 12.0f;

        bool ContainsInsensitive(const std::string& haystack, const std::string& needle) {
            if (needle.empty()) return true;
            auto it = std::search(
                haystack.begin(), haystack.end(),
                needle.begin(), needle.end(),
                [](char a, char b) {
                    return std::tolower(static_cast<unsigned char>(a))
                        == std::tolower(static_cast<unsigned char>(b));
                });
            return it != haystack.end();
        }
    } // namespace

    SceneHierarchyPanel::SceneHierarchyPanel() {
        m_SearchBuffer[0] = '\0';
    }

    SceneHierarchyPanel::SceneHierarchyPanel(Scene* scene)
        : m_Scene(scene) { m_SearchBuffer[0] = '\0'; }

    SceneHierarchyPanel::~SceneHierarchyPanel() {
        m_SelectionSubscription.Unsubscribe();
    }

    void SceneHierarchyPanel::Init() {
        // 【核心解耦】：监听来自 Viewport 的拾取事件，同步树面板选中状态。
        // 保存 SubscriptionHandle：重复 Init 会先取消旧订阅，面板析构时
        // 自动取消，避免悬空 this 回调。
        m_SelectionSubscription = EventBus::Subscribe<EntitySelectedEvent>(
            [this](const EntitySelectedEvent& e) {
                SetSelected(e.Entity);
            }
        );
    }

    void SceneHierarchyPanel::SetScene(Scene* scene) {
        m_Scene = scene;
        m_Selected = nullptr;
        m_RenamingNodeId = 0;
        m_Expanded.clear();
        m_FlatRows.clear();
        m_HiddenObjects.clear();
        m_LockedObjects.clear();
        m_NodeData.clear();
        m_MultiSelected.clear();
        m_MultiSelectActive = false;
    }

    void SceneHierarchyPanel::SetSelected(GameObject* obj) {
        m_Selected = obj;
        m_MultiSelected.clear();
        if (m_SelectionCallback) m_SelectionCallback(obj);
        NotifySelectionListeners(obj);
    }

    void SceneHierarchyPanel::ClearSelection() {
        m_Selected = nullptr;
        m_MultiSelected.clear();
        m_MultiSelectActive = false;
        if (m_SelectionCallback) m_SelectionCallback(nullptr);
        NotifySelectionListeners(nullptr);
    }

    const char* SceneHierarchyPanel::GetEntityIcon(GameObject* obj) const {
        if (!obj) return ICON_FA_CUBE;
        if (obj->HasComponent<MeshRendererComponent>()) return ICON_FA_CUBES;
        if (!obj->GetChildren().empty()) return ICON_FA_CUBE; // no ICON_FA_FOLDER
        return ICON_FA_CUBE;
    }

    std::string SceneHierarchyPanel::GetEntityType(GameObject* obj) const {
        if (!obj) return "None";
        if (obj->HasComponent<MeshRendererComponent>()) return "Mesh";
        if (!obj->GetChildren().empty()) return "Group";
        return "Empty";
    }

    // ═══════════════════════════════════════════════════════════════
    // 搜索过滤：关键字 + t:类型
    // ═══════════════════════════════════════════════════════════════

    void SceneHierarchyPanel::ParseSearchText() {
        m_FilterText.clear();
        m_FilterType.clear();

        std::istringstream stream{ std::string(m_SearchBuffer) };
        std::string token;
        while (stream >> token) {
            if (token.rfind("t:", 0) == 0 && token.size() > 2) {
                m_FilterType = token.substr(2);
                continue;
            }

            if (!m_FilterText.empty()) m_FilterText += ' ';
            m_FilterText += token;
        }

        m_HasFilter = !m_FilterText.empty() || !m_FilterType.empty();
    }

    bool SceneHierarchyPanel::PassesFilter(GameObject* obj, const std::string& name) const {
        if (!m_FilterType.empty()
            && !ContainsInsensitive(GetEntityType(obj), m_FilterType)) {
            return false;
        }

        return m_FilterText.empty() || ContainsInsensitive(name, m_FilterText);
    }

    bool SceneHierarchyPanel::IsObjectHidden(const GameObject* obj) const {
        for (const GameObject* current = obj; current;
             current = current->GetParent()) {
            if (m_HiddenObjects.count(current->GetID()) > 0) return true;
        }
        return false;
    }

    // ═══════════════════════════════════════════════════════════════
    // 扁平化投影（可见行数组，供 ImGuiListClipper 虚拟化）
    // ═══════════════════════════════════════════════════════════════

    void SceneHierarchyPanel::RebuildFlatRows() {
        m_FlatRows.clear();
        if (!m_Scene) return;

        ParseSearchText();

        if (!m_HasFilter) {
            for (const auto& obj : m_Scene->GetObjects())
                VisitVisible(obj.get(), 0);
            return;
        }

        std::unordered_set<uint32> matched;
        std::unordered_set<uint32> ancestors;
        for (const auto& obj : m_Scene->GetObjects())
            CollectMatches(obj.get(), matched, ancestors);

        for (const auto& obj : m_Scene->GetObjects())
            VisitFiltered(obj.get(), 0, matched, ancestors);
    }

    void SceneHierarchyPanel::VisitVisible(GameObject* obj, int depth) {
        if (!obj) return;
        // 隐藏隔离：自身或任一祖先被隐藏时整棵子树不出现在行数组里。
        if (IsObjectHidden(obj)) return;

        const auto& children = obj->GetChildren();
        const bool expanded = m_Expanded.count(obj->GetID()) > 0;
        m_FlatRows.push_back(SceneHierarchyRow{ obj, depth, !children.empty(), expanded, false });

        if (!expanded) return;
        for (const auto& child : children)
            VisitVisible(child.get(), depth + 1);
    }

    void SceneHierarchyPanel::CollectMatches(
        GameObject* obj,
        std::unordered_set<uint32>& matched,
        std::unordered_set<uint32>& ancestors) {
        if (!obj) return;

        if (PassesFilter(obj, obj->GetName())) {
            matched.insert(obj->GetID());
            for (GameObject* parent = obj->GetParent(); parent; parent = parent->GetParent())
                ancestors.insert(parent->GetID());
        }

        for (const auto& child : obj->GetChildren())
            CollectMatches(child.get(), matched, ancestors);
    }

    void SceneHierarchyPanel::VisitFiltered(
        GameObject* obj,
        int depth,
        const std::unordered_set<uint32>& matched,
        const std::unordered_set<uint32>& ancestors) {
        if (!obj) return;

        if (IsObjectHidden(obj)) return;

        const bool isMatch = matched.count(obj->GetID()) > 0;
        const bool isAncestor = ancestors.count(obj->GetID()) > 0;
        if (!isMatch && !isAncestor) return;

        const auto& children = obj->GetChildren();
        m_FlatRows.push_back(SceneHierarchyRow{
            obj, depth, !children.empty(), true, !isMatch });

        for (const auto& child : children)
            VisitFiltered(child.get(), depth + 1, matched, ancestors);
    }

    // ═══════════════════════════════════════════════════════════════
    // OnImGui
    // ═══════════════════════════════════════════════════════════════

    void SceneHierarchyPanel::OnImGui() {
        if (!m_Visible) return;

        ImGui::SetNextWindowSize(ImVec2(320, 500), ImGuiCond_FirstUseEver);
        ImGui::Begin("Hierarchy", &m_Visible);

        if (!m_Scene) {
            ImGui::TextDisabled("  No Active Scene");
            ImGui::End();
            return;
        }

        DrawToolbar();
        RebuildFlatRows();

        const float footerHeight = ImGui::GetTextLineHeightWithSpacing();

        ImGui::BeginChild("HierarchyRows", ImVec2(0, -footerHeight), false,
                          ImGuiWindowFlags_AlwaysVerticalScrollbar);

        if (ImGui::BeginTable("HierarchyTable", 4,
                              ImGuiTableFlags_RowBg | ImGuiTableFlags_NoBordersInBody)) {
            ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 84.0f);
            ImGui::TableSetupColumn("Vis", ImGuiTableColumnFlags_WidthFixed, 30.0f);
            ImGui::TableSetupColumn("Lock", ImGuiTableColumnFlags_WidthFixed, 30.0f);
            ImGui::TableHeadersRow();

            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(m_FlatRows.size()));
            while (clipper.Step()) {
                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i)
                    DrawRow(m_FlatRows[static_cast<size_t>(i)]);
            }

            ImGui::EndTable();
        }

        // 空白区域接收拖拽 + 右键
        ImGui::InvisibleButton("HierBlank", ImVec2(-1, 24.0f));
        HandleDragDropToRoot();
        if (ImGui::BeginPopupContextItem("HierarchyCtx_Empty")) {
            if (ImGui::MenuItem(ICON_FA_PLUS " Create Empty")) {
                auto obj = std::make_shared<GameObject>("Empty Object");
                m_Scene->AddObject(obj);
                if (m_UndoStack)
                    m_UndoStack->PushCommand(
                        std::make_unique<CreateGameObjectCommand>(m_Scene, obj, nullptr));
                SetSelected(obj.get());
                EventBus::Publish(EntitySelectedEvent{ obj.get() });
            }
            if (ImGui::MenuItem(ICON_FA_CUBE " Create Cube")) {
                auto obj = std::make_shared<GameObject>("Cube");
                obj->AddComponent<MeshRendererComponent>();
                m_Scene->AddObject(obj);
                if (m_UndoStack)
                    m_UndoStack->PushCommand(
                        std::make_unique<CreateGameObjectCommand>(m_Scene, obj, nullptr));
                SetSelected(obj.get());
                EventBus::Publish(EntitySelectedEvent{ obj.get() });
            }
            ImGui::EndPopup();
        }

        ProcessPendingActions();
        ImGui::EndChild();

        const int selectedCount =
            static_cast<int>(GetSelectedObjects().size());
        ImGui::TextDisabled("%d rows · %d selected",
                            static_cast<int>(m_FlatRows.size()), selectedCount);

        if (m_RenamingNodeId == 0 && !ImGui::GetIO().WantTextInput &&
            ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) &&
            ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
            DeleteSelectedObjects();
        }

        ImGui::End();
    }

    void SceneHierarchyPanel::DrawToolbar() {
        ImGui::PushItemWidth(-64.0f);
        ImGui::InputTextWithHint("##HierSearch", ICON_FA_SEARCH " Search (t:type)",
                                 m_SearchBuffer, sizeof(m_SearchBuffer));
        ImGui::PopItemWidth();
        ImGui::SameLine();
        if (ImGui::SmallButton(ICON_FA_PLUS))
            ImGui::OpenPopup("HierarchyCtx_Empty");

        ImGui::SameLine();
        ImGui::BeginDisabled(m_HiddenObjects.empty());
        if (ImGui::SmallButton(ICON_FA_EYE)) ClearHiddenObjects();
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Show all hidden objects (%zu)",
                              m_HiddenObjects.size());

        if (ImGui::BeginPopup("HierarchyCtx_Empty")) {
            if (ImGui::MenuItem(ICON_FA_PLUS " Create Empty")) {
                auto obj = std::make_shared<GameObject>("Empty Object");
                m_Scene->AddObject(obj);
                if (m_UndoStack)
                    m_UndoStack->PushCommand(
                        std::make_unique<CreateGameObjectCommand>(m_Scene, obj, nullptr));
                SetSelected(obj.get());
                EventBus::Publish(EntitySelectedEvent{ obj.get() });
            }
            if (ImGui::MenuItem(ICON_FA_CUBE " Create Cube")) {
                auto obj = std::make_shared<GameObject>("Cube");
                obj->AddComponent<MeshRendererComponent>();
                m_Scene->AddObject(obj);
                if (m_UndoStack)
                    m_UndoStack->PushCommand(
                        std::make_unique<CreateGameObjectCommand>(m_Scene, obj, nullptr));
                SetSelected(obj.get());
                EventBus::Publish(EntitySelectedEvent{ obj.get() });
            }
            ImGui::EndPopup();
        }

        ImGui::Separator();
    }

    void SceneHierarchyPanel::DrawRow(const SceneHierarchyRow& row) {
        GameObject* obj = row.Object;
        if (!obj) return;

        const uint32 objectId = obj->GetID();
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::PushID(static_cast<int>(objectId));

        // Indent guides: one 1px line per ancestor level.
        const ImVec2 start = ImGui::GetCursorScreenPos();
        for (int depth = 0; depth < row.Depth; ++depth) {
            const float x = start.x + depth * kIndentWidth + kIndentWidth * 0.5f;
            ImGui::GetWindowDrawList()->AddLine(
                ImVec2(x, start.y),
                ImVec2(x, start.y + ImGui::GetTextLineHeightWithSpacing()),
                IM_COL32(255, 255, 255, 22));
        }

        if (row.Depth > 0) {
            ImGui::Dummy(ImVec2(row.Depth * kIndentWidth, 0));
            ImGui::SameLine();
        }

        if (row.HasChildren) {
            if (ImGui::SmallButton(row.Expanded ? "v" : ">")) {
                if (ImGui::GetIO().KeyAlt) {
                    SetSubtreeExpanded(obj, !row.Expanded);
                } else if (row.Expanded) {
                    m_Expanded.erase(objectId);
                } else {
                    m_Expanded.insert(objectId);
                }
            }
        } else {
            ImGui::Dummy(ImVec2(16.0f, 0));
        }
        ImGui::SameLine();

        const bool disabled = !obj->IsActiveInHierarchy();
        const bool locked = IsObjectOrAncestorLocked(obj);
        if (disabled) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.5f, 0.5f, 0.5f, 1.0f));
        if (row.Ghost) ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * 0.55f);

        if (m_RenamingNodeId == objectId) {
            ImGui::PushItemWidth(-1);
            if (m_RenameFocusPending) {
                ImGui::SetKeyboardFocusHere();
                m_RenameFocusPending = false;
            }
            if (ImGui::InputText("##Rename", m_RenameBuffer, sizeof(m_RenameBuffer),
                                 ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll)) {
                obj->SetName(m_RenameBuffer);
                m_RenamingNodeId = 0;
            }
            if (ImGui::IsItemDeactivatedAfterEdit()) m_RenamingNodeId = 0;
            ImGui::PopItemWidth();
        } else {
            std::string label = std::string(GetEntityIcon(obj)) + " " + obj->GetName();
            const bool selected = m_Selected == obj || m_MultiSelected.count(obj) > 0;

            if (ImGui::Selectable(label.c_str(), selected, ImGuiSelectableFlags_AllowDoubleClick)) {
                if (ImGui::GetIO().KeyCtrl) {
                    ToggleObjectSelection(obj);
                } else {
                    SetSelected(obj);
                }

                EventBus::Publish(EntitySelectedEvent{ obj });
                m_Expanded.insert(objectId);

                if (!locked && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    m_RenamingNodeId = objectId;
                    std::strncpy(m_RenameBuffer, obj->GetName().c_str(), sizeof(m_RenameBuffer));
                    m_RenameBuffer[sizeof(m_RenameBuffer) - 1] = '\0';
                    m_RenameFocusPending = true;
                }
            }

            const uint32 colorTag = GetObjectColorTag(obj);
            if (colorTag != 0) {
                const EditorHierarchyColor color =
                    EditorHierarchyColorTagColor(colorTag);
                const ImVec2 rowMin = ImGui::GetItemRectMin();
                const ImVec2 rowMax = ImGui::GetItemRectMax();
                ImGui::GetWindowDrawList()->AddRectFilled(
                    ImVec2(rowMin.x, rowMin.y + 2.0f),
                    ImVec2(rowMin.x + 3.0f, rowMax.y - 2.0f),
                    IM_COL32(color.r, color.g, color.b, color.a), 1.0f);
            }

            if (!locked && m_Selected == obj && ImGui::IsKeyPressed(ImGuiKey_F2) && m_RenamingNodeId == 0) {
                m_RenamingNodeId = objectId;
                std::strncpy(m_RenameBuffer, obj->GetName().c_str(), sizeof(m_RenameBuffer));
                m_RenameBuffer[sizeof(m_RenameBuffer) - 1] = '\0';
                m_RenameFocusPending = true;
            }

            // ── Drag & Drop：拖拽源 ──
            if (!locked && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
                uint32 id = objectId;
                ImGui::SetDragDropPayload("HIERARCHY_ENTITY", &id, sizeof(uint32));
                ImGui::Text("%s %s", GetEntityIcon(obj), obj->GetName().c_str());
                ImGui::EndDragDropSource();
            }

            // ── Drag & Drop：拖拽目标（Before / Inside / After） ──
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("HIERARCHY_ENTITY")) {
                    const uint32 droppedId = *static_cast<const uint32*>(payload->Data);
                    GameObject* dropped = m_Scene->FindByID(droppedId);
                    if (dropped && CanReparent(dropped, obj)) {
                        const ImVec2 min = ImGui::GetItemRectMin();
                        const ImVec2 max = ImGui::GetItemRectMax();
                        const float height = std::max(1.0f, max.y - min.y);
                        const float ratio = (ImGui::GetIO().MousePos.y - min.y) / height;

                        if (ratio > 0.75f) {
                            GameObject* parent = obj->GetParent();
                            const auto& siblings = parent ? parent->GetChildren()
                                                          : m_Scene->GetObjects();
                            int index = 0;
                            for (size_t i = 0; i < siblings.size(); ++i) {
                                if (siblings[i].get() == obj) { index = static_cast<int>(i) + 1; break; }
                            }
                            Reparent(dropped, parent, parent ? index : -1);
                        } else if (ratio < 0.25f) {
                            GameObject* parent = obj->GetParent();
                            const auto& siblings = parent ? parent->GetChildren()
                                                          : m_Scene->GetObjects();
                            int index = 0;
                            for (size_t i = 0; i < siblings.size(); ++i) {
                                if (siblings[i].get() == obj) { index = static_cast<int>(i); break; }
                            }
                            Reparent(dropped, parent, parent ? index : -1);
                        } else {
                            Reparent(dropped, obj, -1);
                        }
                    }
                }
                ImGui::EndDragDropTarget();
            }

            if (ImGui::IsItemHovered() && ImGui::GetDragDropPayload()) {
                const ImVec2 min = ImGui::GetItemRectMin();
                const ImVec2 max = ImGui::GetItemRectMax();
                const float height = std::max(1.0f, max.y - min.y);
                const float ratio = (ImGui::GetIO().MousePos.y - min.y) / height;
                ImDrawList* draw = ImGui::GetWindowDrawList();
                if (ratio <= 0.25f || ratio >= 0.75f) {
                    const float y = ratio >= 0.75f ? max.y - 1.0f : min.y + 1.0f;
                    draw->AddLine(ImVec2(min.x, y), ImVec2(max.x, y),
                                  IM_COL32(90, 160, 240, 255), 2.0f);
                } else {
                    draw->AddRect(ImVec2(min.x, min.y), ImVec2(max.x, max.y),
                                  IM_COL32(90, 160, 240, 200), 2.0f);
                }
            }

            if (ImGui::BeginPopupContextItem("HierarchyRowCtx")) {
                const auto selectedBefore = GetSelectedObjects();
                const bool partOfMulti =
                    selectedBefore.size() > 1 &&
                    (m_Selected == obj ||
                     m_MultiSelected.count(obj) > 0);
                if (!partOfMulti) {
                    SetSelected(obj);
                    EventBus::Publish(EntitySelectedEvent{ obj });
                }
                if (GetSelectedObjects().size() > 1) {
                    ImGui::TextDisabled("%zu objects selected",
                                        GetSelectedObjects().size());
                    ImGui::Separator();
                    if (ImGui::MenuItem(ICON_FA_TRASH " Delete Selected"))
                        m_PendingDeleteSelected = true;
                } else {
                    DrawContextMenuItems(obj);
                }
                ImGui::EndPopup();
            }
        }

        if (row.Ghost) ImGui::PopStyleVar();
        if (disabled) ImGui::PopStyleColor();

        ImGui::TableSetColumnIndex(1);
        ImGui::TextDisabled("%s", GetEntityType(obj).c_str());

        ImGui::TableSetColumnIndex(2);
        const bool hidden = IsObjectHidden(obj);
        if (ImGui::SmallButton(hidden ? ICON_FA_EYE_SLASH : ICON_FA_EYE)) {
            // 隐藏何物由面板决定，行构建据此裁剪整棵子树（不是只改标志位）。
            SetObjectHidden(obj, !m_HiddenObjects.count(objectId));
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(hidden ? "Show in outliner" : "Hide in outliner");

        ImGui::TableSetColumnIndex(3);
        if (ImGui::SmallButton(locked ? ICON_FA_LOCK : ICON_FA_UNLOCK)) {
            SetObjectLocked(obj, !IsObjectLocked(obj));
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip(locked ? "Unlock in outliner"
                                     : "Lock in outliner");

        ImGui::PopID();
    }

    void SceneHierarchyPanel::DrawContextMenuItems(GameObject* obj) {
        if (!obj) return;

        ImGui::TextDisabled("%s", obj->GetName().c_str());
        ImGui::Separator();

        const bool locked = IsObjectOrAncestorLocked(obj);
        if (ImGui::MenuItem(ICON_FA_PLUS " Create Empty Parent", nullptr,
                            false, !locked))
            CreateEmptyParent(obj);
        if (ImGui::MenuItem(ICON_FA_CUBES " Duplicate", nullptr, false,
                            !locked))
            DuplicateObject(obj);
        if (ImGui::MenuItem(ICON_FA_WRENCH " Rename", "F2", false,
                            !locked)) {
            m_RenamingNodeId = obj->GetID();
            std::strncpy(m_RenameBuffer, obj->GetName().c_str(), sizeof(m_RenameBuffer));
            m_RenameBuffer[sizeof(m_RenameBuffer) - 1] = '\0';
            m_RenameFocusPending = true;
        }
        if (ImGui::MenuItem(locked ? ICON_FA_UNLOCK " Unlock in Outliner"
                                   : ICON_FA_LOCK " Lock in Outliner")) {
            SetObjectLocked(obj, !IsObjectLocked(obj));
        }

        if (ImGui::BeginMenu("Color Tag")) {
            const uint32 currentTag = GetObjectColorTag(obj);
            if (ImGui::MenuItem("None", nullptr, currentTag == 0)) {
                SetObjectColorTag(obj, 0);
            }
            for (uint32 tag = 1; tag <= kEditorHierarchyColorTagCount; ++tag) {
                const EditorHierarchyColor color =
                    EditorHierarchyColorTagColor(tag);
                char label[64];
                std::snprintf(label, sizeof(label), "%s##colorTag%u",
                              EditorHierarchyColorTagName(tag), tag);
                ImGui::PushStyleColor(
                    ImGuiCol_Text,
                    ImVec4(color.r / 255.0f, color.g / 255.0f,
                           color.b / 255.0f, 1.0f));
                if (ImGui::MenuItem(label, nullptr, currentTag == tag)) {
                    SetObjectColorTag(obj, tag);
                }
                ImGui::PopStyleColor();
            }
            ImGui::EndMenu();
        }

        ImGui::Separator();
        const bool hidden = IsObjectHidden(obj);
        if (ImGui::MenuItem(hidden ? "Show in Outliner" : "Hide in Outliner")) {
            SetObjectHidden(obj, !m_HiddenObjects.count(obj->GetID()));
        }
        if (!m_HiddenObjects.empty() && ImGui::MenuItem("Show All Hidden"))
            ClearHiddenObjects();

        ImGui::Separator();
        if (ImGui::MenuItem(ICON_FA_TRASH " Delete", "Del", false,
                            !locked)) {
            m_PendingDestroyObj = KeepAlive(obj);
        }
    }

    void SceneHierarchyPanel::SetSubtreeExpanded(GameObject* obj, bool expanded) {
        if (!obj) return;

        if (expanded) m_Expanded.insert(obj->GetID());
        else m_Expanded.erase(obj->GetID());

        for (const auto& child : obj->GetChildren())
            SetSubtreeExpanded(child.get(), expanded);
    }

    bool SceneHierarchyPanel::CanReparent(GameObject* child, GameObject* parent) const {
        if (!child || child == parent) return false;
        if (IsObjectOrAncestorLocked(child)) return false;
        if (parent && IsObjectOrAncestorLocked(parent)) return false;
        for (GameObject* ancestor = parent; ancestor; ancestor = ancestor->GetParent())
            if (ancestor == child) return false;
        return true;
    }

    bool SceneHierarchyPanel::IsObjectInScene(const GameObject* obj) const {
        return obj && m_Scene && m_Scene->FindByID(obj->GetID()) == obj;
    }

    std::vector<GameObject*> SceneHierarchyPanel::GetSelectedObjects() const {
        std::vector<GameObject*> result;
        auto addUnique = [&](GameObject* obj) {
            if (!IsObjectInScene(obj)) return;
            if (std::find(result.begin(), result.end(), obj) != result.end())
                return;
            result.push_back(obj);
        };
        addUnique(m_Selected);
        for (GameObject* obj : m_MultiSelected) addUnique(obj);
        return result;
    }

    void SceneHierarchyPanel::ToggleObjectSelection(GameObject* obj) {
        if (!IsObjectInScene(obj)) return;
        if (obj == m_Selected) return;
        if (m_MultiSelected.count(obj)) m_MultiSelected.erase(obj);
        else m_MultiSelected.insert(obj);
        m_MultiSelectActive = !m_MultiSelected.empty();
    }

    bool SceneHierarchyPanel::SetObjectColorTag(GameObject* obj,
                                                uint32 colorTag) {
        if (!IsObjectInScene(obj) ||
            !IsValidEditorHierarchyColorTag(colorTag))
            return false;
        if (colorTag == 0) m_NodeData.erase(obj->GetID());
        else m_NodeData[obj->GetID()] = colorTag;
        return true;
    }

    uint32 SceneHierarchyPanel::GetObjectColorTag(
        const GameObject* obj) const {
        if (!IsObjectInScene(obj)) return 0;
        const auto it = m_NodeData.find(obj->GetID());
        return it == m_NodeData.end() ? 0 : it->second;
    }

    bool SceneHierarchyPanel::SetObjectLocked(GameObject* obj, bool locked) {
        if (!obj || !m_Scene) return false;
        if (m_Scene->FindByID(obj->GetID()) != obj) return false;
        if (locked) m_LockedObjects.insert(obj->GetID());
        else m_LockedObjects.erase(obj->GetID());
        return true;
    }

    bool SceneHierarchyPanel::IsObjectLocked(const GameObject* obj) const {
        return obj && m_LockedObjects.count(obj->GetID()) > 0;
    }

    bool SceneHierarchyPanel::IsObjectOrAncestorLocked(
        const GameObject* obj) const {
        for (const GameObject* current = obj; current;
             current = current->GetParent()) {
            if (m_LockedObjects.count(current->GetID()) > 0) return true;
        }
        return false;
    }

    bool SceneHierarchyPanel::IsSubtreeLocked(const GameObject* obj) const {
        if (!obj) return false;
        if (m_LockedObjects.count(obj->GetID()) > 0) return true;
        for (const auto& child : obj->GetChildren()) {
            if (IsSubtreeLocked(child.get())) return true;
        }
        return false;
    }

    std::shared_ptr<GameObject> SceneHierarchyPanel::KeepAlive(GameObject* obj) const {
        if (!obj) return nullptr;

        if (GameObject* parent = obj->GetParent()) {
            for (const auto& candidate : parent->GetChildren())
                if (candidate.get() == obj) return candidate;
        }

        if (m_Scene) {
            for (const auto& candidate : m_Scene->GetObjects())
                if (candidate.get() == obj) return candidate;
        }

        return nullptr;
    }

    bool SceneHierarchyPanel::Reparent(GameObject* child, GameObject* parent, int index) {
        if (!child || !CanReparent(child, parent) || !m_Scene) return false;
        const uint64 entityId = child->GetSceneEntityId();
        if (entityId == 0) return false;

        auto indexOf = [](GameObject* obj,
                          const std::vector<std::shared_ptr<GameObject>>& list) {
            for (size_t i = 0; i < list.size(); ++i)
                if (list[i].get() == obj) return static_cast<int>(i);
            return -1;
        };
        GameObject* oldParent = child->GetParent();
        const uint64 oldParentId = oldParent ? oldParent->GetSceneEntityId() : 0;
        const int oldIndex = indexOf(
            child, oldParent ? oldParent->GetChildren() : m_Scene->GetObjects());
        const uint64 newParentId = parent ? parent->GetSceneEntityId() : 0;

        // Entity-ID based move keeps Scene registration/parent lists in sync
        // for both "child -> root" and "root -> child" transitions.
        std::string error;
        if (oldParentId == newParentId) {
            if (index < 0 || index == oldIndex) return true;
            if (!m_Scene->SetEntitySiblingIndex(entityId, index, &error))
                return false;
        } else {
            if (!m_Scene->SetEntityParent(entityId, newParentId,
                                          ReparentMode::KeepLocal, &error))
                return false;
            if (index >= 0)
                (void)m_Scene->SetEntitySiblingIndex(entityId, index, &error);
            if (parent) m_Expanded.insert(parent->GetID());
        }

        const int newIndex = indexOf(
            child, parent ? parent->GetChildren() : m_Scene->GetObjects());
        if (m_UndoStack && newIndex >= 0 &&
            (oldParentId != newParentId || newIndex != oldIndex)) {
            m_UndoStack->PushCommand(std::make_unique<ReparentObjectCommand>(
                m_Scene, entityId, oldParentId, oldIndex, newParentId,
                newIndex));
        }
        return true;
    }

    void SceneHierarchyPanel::CreateEmptyParent(GameObject* obj) {
        if (!obj || !m_Scene || IsObjectOrAncestorLocked(obj)) return;

        auto keepAlive = KeepAlive(obj);
        if (!keepAlive) return;

        GameObject* oldParent = obj->GetParent();
        auto holder = std::make_shared<GameObject>("Empty Parent");
        if (oldParent) oldParent->AddChild(holder);
        else m_Scene->AddObject(holder);

        holder->AddChild(keepAlive);
        m_Expanded.insert(holder->GetID());

        if (m_UndoStack) {
            m_UndoStack->PushCommand(
                std::make_unique<CreateGameObjectCommand>(m_Scene, holder, oldParent));
        }

        SetSelected(holder.get());
        EventBus::Publish(EntitySelectedEvent{ holder.get() });
    }

    bool SceneHierarchyPanel::DuplicateObject(GameObject* obj) {
        if (!obj || !m_Scene) return false;
        if (IsObjectOrAncestorLocked(obj) || IsSubtreeLocked(obj))
            return false;
        const uint64 sourceId = obj->GetSceneEntityId();
        if (sourceId == 0) return false;
        uint64 newRootId = 0;
        std::unordered_map<uint64, uint64> idMap;
        if (!m_Scene->DuplicateEntity(sourceId, true, &newRootId, &idMap))
            return false;
        GameObject* newRoot = m_Scene->FindByEntityId(newRootId);
        if (!newRoot) return false;
        if (m_UndoStack) {
            std::vector<std::pair<int, GameObject*>> clones;
            clones.reserve(idMap.size());
            for (const auto& entry : idMap) {
                GameObject* clone = m_Scene->FindByEntityId(entry.second);
                if (!clone) continue;
                int depth = 0;
                for (GameObject* parent = clone->GetParent(); parent;
                     parent = parent->GetParent())
                    ++depth;
                clones.emplace_back(depth, clone);
            }
            std::sort(clones.begin(), clones.end(),
                      [](const auto& a, const auto& b) {
                          if (a.first != b.first) return a.first < b.first;
                          return a.second->GetID() < b.second->GetID();
                      });
            for (const auto& entry : clones) {
                auto keep = KeepAlive(entry.second);
                if (keep) {
                    m_UndoStack->PushCommand(
                        std::make_unique<CreateGameObjectCommand>(m_Scene,
                                                                  keep));
                }
            }
        }
        if (GameObject* parent = newRoot->GetParent())
            m_Expanded.insert(parent->GetID());
        SetSelected(newRoot);
        EventBus::Publish(EntitySelectedEvent{ newRoot });
        return true;
    }

    bool SceneHierarchyPanel::DeleteSelectedObjects() {
        if (!m_Scene) return false;
        const std::vector<GameObject*> selected = GetSelectedObjects();
        if (selected.empty()) return false;

        // Keep only top-most selected nodes (a selected ancestor already
        // covers its selected descendants). Reject the whole batch if any
        // target is locked or contains a locked descendant.
        std::vector<GameObject*> roots;
        for (GameObject* obj : selected) {
            if (!obj) continue;
            bool ancestorSelected = false;
            for (GameObject* parent = obj->GetParent(); parent;
                 parent = parent->GetParent()) {
                if (std::find(selected.begin(), selected.end(), parent) !=
                    selected.end()) {
                    ancestorSelected = true;
                    break;
                }
            }
            if (ancestorSelected) continue;
            if (IsObjectOrAncestorLocked(obj) || IsSubtreeLocked(obj))
                return false;
            roots.push_back(obj);
        }
        if (roots.empty()) return false;

        auto siblingIndexOf = [this](GameObject* obj) -> int {
            if (!obj) return 0;
            if (GameObject* parent = obj->GetParent()) {
                const auto& siblings = parent->GetChildren();
                for (size_t i = 0; i < siblings.size(); ++i)
                    if (siblings[i].get() == obj) return static_cast<int>(i);
                return 0;
            }
            if (m_Scene) {
                const auto& rootsList = m_Scene->GetObjects();
                for (size_t i = 0; i < rootsList.size(); ++i)
                    if (rootsList[i].get() == obj) return static_cast<int>(i);
            }
            return 0;
        };
        // Delete higher sibling indices first so the compound command's
        // reverse-order undo restores original sibling order.
        std::sort(roots.begin(), roots.end(), [&](GameObject* a, GameObject* b) {
            if (a->GetParent() != b->GetParent())
                return std::less<GameObject*>{}(a->GetParent(), b->GetParent());
            return siblingIndexOf(a) > siblingIndexOf(b);
        });

        std::vector<uint32> removedIds;
        auto collectIds = [&](GameObject* obj, auto&& self) -> void {
            if (!obj) return;
            removedIds.push_back(obj->GetID());
            for (const auto& child : obj->GetChildren())
                self(child.get(), self);
        };
        for (GameObject* root : roots) collectIds(root, collectIds);

        if (m_UndoStack) m_UndoStack->OpenGroup("Delete Selected");
        bool ok = true;
        for (GameObject* obj : roots) {
            if (m_UndoStack) {
                auto command =
                    std::make_unique<DeleteGameObjectCommand>(m_Scene, obj);
                command->Execute();
                m_UndoStack->PushCommand(std::move(command));
            } else if (!m_Scene->RemoveObject(obj)) {
                ok = false;
                break;
            }
        }
        if (m_UndoStack) m_UndoStack->CloseGroup();
        if (!ok) return false;

        const bool hadSelection =
            m_Selected != nullptr || !m_MultiSelected.empty();
        m_Selected = nullptr;
        m_MultiSelected.clear();
        m_MultiSelectActive = false;
        for (uint32 id : removedIds) {
            m_Expanded.erase(id);
            m_HiddenObjects.erase(id);
            m_LockedObjects.erase(id);
            m_NodeData.erase(id);
        }
        if (hadSelection)
            EventBus::Publish(EntitySelectedEvent{ nullptr });
        return true;
    }

    bool SceneHierarchyPanel::DeleteObject(GameObject* obj) {
        if (!obj || !m_Scene) return false;
        if (IsObjectOrAncestorLocked(obj) || IsSubtreeLocked(obj))
            return false;

        const uint32 id = obj->GetID();
        std::unique_ptr<DeleteGameObjectCommand> command;
        if (m_UndoStack) command = std::make_unique<DeleteGameObjectCommand>(m_Scene, obj);

        if (command) command->Execute();
        else m_Scene->RemoveObject(obj);

        if (m_Selected == obj) {
            m_Selected = nullptr;
            EventBus::Publish(EntitySelectedEvent{ nullptr });
        }

        m_MultiSelected.erase(obj);
        m_Expanded.erase(id);
        m_HiddenObjects.erase(id);
        m_LockedObjects.erase(id);
        m_NodeData.erase(id);

        if (command) m_UndoStack->PushCommand(std::move(command));
        return true;
    }

    void SceneHierarchyPanel::HandleDragDropToRoot() {
        if (!ImGui::BeginDragDropTarget()) return;

        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("HIERARCHY_ENTITY")) {
            const uint32 droppedId = *static_cast<const uint32*>(payload->Data);
            if (GameObject* dropped = m_Scene ? m_Scene->FindByID(droppedId) : nullptr) {
                Reparent(dropped, nullptr, -1);
            }
        }

        ImGui::EndDragDropTarget();
    }

    // ═══════════════════════════════════════════════════════════════
    // 大纲视图隔离 / 监听者 / 按名定位
    // ═══════════════════════════════════════════════════════════════

    bool SceneHierarchyPanel::SetObjectHidden(GameObject* obj, bool hidden) {
        if (!IsObjectInScene(obj)) return false;
        const uint32 id = obj->GetID();
        if (hidden) {
            m_HiddenObjects.insert(id);
            // 选中项被移出行数组后不应保留"隐形选中"，否则 Inspector 仍
            // 指向用户看不见的行。此时就地取消选中并通知监听者。
            if (m_Selected == obj) {
                ClearSelection();
            } else {
                m_MultiSelected.erase(obj);
                m_MultiSelectActive = !m_MultiSelected.empty();
            }
        } else {
            m_HiddenObjects.erase(id);
        }
        return true;
    }

    void SceneHierarchyPanel::ClearHiddenObjects() {
        m_HiddenObjects.clear();
    }

    bool SceneHierarchyPanel::SelectObjectByName(const std::string& objectName) {
        if (!m_Scene || objectName.empty()) return false;

        auto equalsInsensitive = [](const std::string& a, const std::string& b) {
            if (a.size() != b.size()) return false;
            return ContainsInsensitive(a, b);
        };

        GameObject* exact = nullptr;
        GameObject* loose = nullptr;
        std::function<void(GameObject*)> visit = [&](GameObject* obj) {
            if (!obj || (exact && loose)) return;
            if (!exact && obj->GetName() == objectName) exact = obj;
            else if (!loose && equalsInsensitive(obj->GetName(), objectName))
                loose = obj;
            for (const auto& child : obj->GetChildren()) visit(child.get());
        };
        for (const auto& obj : m_Scene->GetObjects()) visit(obj.get());

        GameObject* target = exact ? exact : loose;
        if (!target) return false;  // Fail-Closed：找不到就保持当前选中

        // 定位目标必须可见：展开所有祖先，并解除自身/祖先的大纲隐藏标记。
        for (GameObject* current = target; current;
             current = current->GetParent()) {
            m_HiddenObjects.erase(current->GetID());
            if (current != target) m_Expanded.insert(current->GetID());
        }

        SetSelected(target);
        return true;
    }

    uint32 SceneHierarchyPanel::AddSelectionListener(SelectionCallback callback) {
        if (!callback) return 0;

        uint32 id = m_NextSelectionListenerId;
        if (id == 0 || m_SelectionListeners.count(id) > 0) {
            id = 1;
            while (m_SelectionListeners.count(id) > 0) ++id;
        }
        m_NextSelectionListenerId = id + 1;  // 允许回绕，新增时跳过已占用键
        m_SelectionListeners.emplace(id, std::move(callback));
        return id;
    }

    bool SceneHierarchyPanel::RemoveSelectionListener(uint32 listenerId) {
        if (listenerId == 0) return false;
        return m_SelectionListeners.erase(listenerId) > 0;
    }

    void SceneHierarchyPanel::NotifySelectionListeners(GameObject* obj) {
        if (m_SelectionListeners.empty()) return;

        // 先快照：监听者可能在回调里增删监听（例如中介者重建接线），
        // 直接遍历容器会让迭代器失效。
        std::vector<SelectionCallback> snapshot;
        snapshot.reserve(m_SelectionListeners.size());
        for (const auto& entry : m_SelectionListeners) snapshot.push_back(entry.second);

        for (const auto& callback : snapshot) {
            if (callback) callback(obj);
        }
    }

    void SceneHierarchyPanel::ProcessPendingActions() {
        if (m_PendingDestroyObj && m_Scene) {
            GameObject* pending = m_PendingDestroyObj.get();
            DeleteObject(pending);
            m_PendingDestroyObj.reset();
        }
        if (m_PendingDeleteSelected && m_Scene) {
            m_PendingDeleteSelected = false;
            DeleteSelectedObjects();
        }

        if (m_PendingReparentChild) {
            if (m_PendingReparentParent) {
                m_PendingReparentParent->AddChild(m_PendingReparentChild);
            } else {
                m_PendingReparentChild->SetParent(nullptr);
            }
            m_PendingReparentChild.reset();
            m_PendingReparentParent.reset();
        }
    }

} // namespace Engine

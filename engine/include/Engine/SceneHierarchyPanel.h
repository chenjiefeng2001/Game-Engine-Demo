#pragma once

#include "Engine/Types.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Scene/SceneManager.h"
#include "Engine/Core/Level/Level.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/EventBus.h"
#include <memory>
#include <string>
#include <vector>
#include <functional>
#include <unordered_map>
#include <unordered_set>
#include <set>

namespace Engine {

    class UndoStack;
    class SceneHierarchyPanel;

    /// <summary>
    /// One visible outliner row. The panel flattens the tree into this array
    /// once per frame and feeds it to ImGuiListClipper, so deep or wide scenes
    /// only pay for the rows that are actually on screen.
    /// </summary>
    struct SceneHierarchyRow {
        GameObject* Object = nullptr;
        int Depth = 0;
        bool HasChildren = false;
        bool Expanded = false;
        /// <summary>Visible only because it is on the path to a search match.</summary>
        bool Ghost = false;
    };

    class SceneHierarchyPanel {
    public:
        SceneHierarchyPanel();
        explicit SceneHierarchyPanel(Scene* scene);
        ~SceneHierarchyPanel();

        SceneHierarchyPanel(const SceneHierarchyPanel&) = delete;
        SceneHierarchyPanel& operator=(const SceneHierarchyPanel&) = delete;

        void Init(); // 注册 EventBus 订阅
        void SetScene(Scene* scene);
        Scene* GetScene() const { return m_Scene; }

        void OnImGui();

        GameObject* GetSelected() const { return m_Selected; }
        void SetSelected(GameObject* obj);
        void ClearSelection();

        using SelectionCallback = std::function<void(GameObject*)>;
        void SetSelectionCallback(SelectionCallback callback) { m_SelectionCallback = std::move(callback); }

        /// <summary>
        /// Optional undo stack for the context menu (create/duplicate/delete).
        /// The panel works without one; it then mutates the scene directly.
        /// </summary>
        void SetUndoStack(UndoStack* stack) { m_UndoStack = stack; }

        /// Returns the primary selection plus unique multi-selection entries
        /// that belong to the bound scene. Primary is always listed first.
        std::vector<GameObject*> GetSelectedObjects() const;

        /// Ctrl-click style toggle for a non-primary object. Primary selection
        /// is left untouched; foreign/null objects are ignored.
        void ToggleObjectSelection(GameObject* obj);

        /// Outliner color tag (0 = none, 1..8 palette). Requires obj to belong
        /// to the bound scene and a valid tag; invalid input fails closed.
        bool SetObjectColorTag(GameObject* obj, uint32 colorTag);
        uint32 GetObjectColorTag(const GameObject* obj) const;

        /// <summary>
        /// Duplicates @p obj and its full subtree through
        /// Scene::DuplicateEntity (preserving transform, supported contract
        /// components and children with fresh entity ids). Records one undo
        /// command per created clone when an undo stack is set. Rejects
        /// null/scene-less/unsupported-component duplicates without mutating
        /// the scene, returning true on success and selecting the new root.
        /// </summary>
        bool DuplicateObject(GameObject* obj);

        /// Locks/unlocks an object in the outliner. Locked objects and any
        /// object with a locked ancestor reject duplicate/delete/reparent and
        /// outliner rename; deleting a subtree containing a locked descendant
        /// is also rejected. Requires obj to belong to the bound scene.
        bool SetObjectLocked(GameObject* obj, bool locked);
        bool IsObjectLocked(const GameObject* obj) const;

        /// Deletes @p obj (with undo when an UndoStack is bound). Returns false
        /// for null/foreign/locked objects or locked descendants.
        bool DeleteObject(GameObject* obj);

        /// Moves @p child under @p parent (or scene root when null) at optional
        /// sibling index. Respects locks/cycles, fails closed on foreign or
        /// unregistered objects, and records one ReparentObjectCommand when an
        /// UndoStack is bound.
        bool Reparent(GameObject* child, GameObject* parent, int index);

        /// Deletes every selected object (primary + multi-selection), merging
        /// nested selections to their top-most ancestor. The whole batch is
        /// rejected fail-closed if any target is locked or contains a locked
        /// descendant. With an UndoStack bound the deletions form one compound
        /// undo step; returns false when the selection is empty or rejected.
        bool DeleteSelectedObjects();

        /// Hides/shows @p obj in the outliner. A hidden object hides its whole
        /// subtree from the flattened rows (Unity-style isolation) without
        /// touching scene state. Requires obj to belong to the bound scene;
        /// null/foreign objects fail closed.
        bool SetObjectHidden(GameObject* obj, bool hidden);

        /// True when @p obj or any of its ancestors is hidden in the outliner.
        bool IsObjectHidden(const GameObject* obj) const;

        /// Restores every hidden object to the outliner.
        void ClearHiddenObjects();

        uint32 GetHiddenObjectCount() const {
            return static_cast<uint32>(m_HiddenObjects.size());
        }

        /// Selects the first object in the bound scene whose name matches
        /// @p objectName (exact match first, then case-insensitive), expanding
        /// every ancestor so the row is reachable. Fails closed - the current
        /// selection is kept - when nothing matches.
        bool SelectObjectByName(const std::string& objectName);

        /// Additional selection observers, notified alongside the single
        /// SetSelectionCallback slot. Lets cross-panel wiring (mediator) listen
        /// without clobbering the editor's Inspector routing. Returns a token
        /// for RemoveSelectionListener; null callbacks are rejected (0).
        uint32 AddSelectionListener(SelectionCallback callback);
        bool RemoveSelectionListener(uint32 listenerId);

        void SetVisible(bool visible) { m_Visible = visible; }
        bool IsVisible() const { return m_Visible; }
        void ToggleVisibility() { m_Visible = !m_Visible; }

        /// <summary>Rows produced by the last flatten (diagnostics/tests).</summary>
        const std::vector<SceneHierarchyRow>& GetFlatRows() const { return m_FlatRows; }

        /// Rebuilds the flattened row projection from the bound scene, the
        /// expansion state and the outliner-hidden set. Called once per frame
        /// by OnImGui; exposed so headless callers can inspect the same rows.
        void RebuildFlatRows();

    private:
        void DrawToolbar();
        void HandleDragDropToRoot();
        void ProcessPendingActions();

        // ── 扁平化 + 虚拟化绘制 ──
        void VisitVisible(GameObject* obj, int depth);
        void VisitFiltered(GameObject* obj,
                           int depth,
                           const std::unordered_set<uint32>& matched,
                           const std::unordered_set<uint32>& ancestors);
        void CollectMatches(GameObject* obj,
                            std::unordered_set<uint32>& matched,
                            std::unordered_set<uint32>& ancestors);
        void DrawRow(const SceneHierarchyRow& row);
        void DrawContextMenuItems(GameObject* obj);
        void SetSubtreeExpanded(GameObject* obj, bool expanded);

        // ── 上下文菜单动作（UndoStack 联动） ──
        void CreateEmptyParent(GameObject* obj);
        bool CanReparent(GameObject* child, GameObject* parent) const;
        bool IsObjectOrAncestorLocked(const GameObject* obj) const;
        bool IsSubtreeLocked(const GameObject* obj) const;
        bool IsObjectInScene(const GameObject* obj) const;
        std::shared_ptr<GameObject> KeepAlive(GameObject* obj) const;

        void NotifySelectionListeners(GameObject* obj);

        const char* GetEntityIcon(GameObject* obj) const;
        std::string GetEntityType(GameObject* obj) const;
        bool PassesFilter(GameObject* obj, const std::string& name) const;
        void ParseSearchText();

        // ── 延迟操作（防止遍历树时修改容器导致迭代器失效） ──
        std::shared_ptr<GameObject> m_PendingDestroyObj;
        bool m_PendingDeleteSelected = false;
        std::shared_ptr<GameObject> m_PendingReparentChild;
        std::shared_ptr<GameObject> m_PendingReparentParent;

        // ── 重命名状态 ──
        uint32 m_RenamingNodeId = 0;
        char m_RenameBuffer[256] = "";
        bool m_RenameFocusPending = false;

        // ── 事件订阅句柄（RAII：重复 Init 或析构时自动取消）──
        SubscriptionHandle m_SelectionSubscription;

        Scene* m_Scene = nullptr;
        GameObject* m_Selected = nullptr;
        SelectionCallback m_SelectionCallback = nullptr;
        bool m_Visible = true;
        UndoStack* m_UndoStack = nullptr;

        char m_SearchBuffer[256] = {};
        std::string m_FilterText;
        std::string m_FilterType;
        bool m_HasFilter = false;

        std::vector<SceneHierarchyRow> m_FlatRows;
        std::unordered_set<uint32> m_Expanded;
        std::unordered_map<uint32, uint32> m_NodeData; // id -> colorTag (简化)
        std::unordered_set<uint32> m_HiddenObjects;
        std::unordered_set<uint32> m_LockedObjects;
        std::unordered_map<uint32, SelectionCallback> m_SelectionListeners;
        uint32 m_NextSelectionListenerId = 1;
        std::unordered_set<std::string> m_CollapsedScenes;
        float m_ScrollY = 0.0f;
        GameObject* m_DragSource = nullptr;
        GameObject* m_DragTarget = nullptr;
        bool m_IsDragging = false;
        std::unordered_set<GameObject*> m_MultiSelected;
        bool m_MultiSelectActive = false;
    };

} // namespace Engine

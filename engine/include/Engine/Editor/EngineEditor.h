#pragma once

/**
 * @file EngineEditor.h
 * @brief 引擎编辑器 — 统一管理所有 UI 面板和菜单的编辑层框架
 */

#include "Engine/Types.h"
#include "Engine/Editor/MainMenuBar.h"
#include "Engine/Editor/Toolbar.h"
#include "Engine/Editor/ViewportPanel.h"
#include "Engine/Editor/EditorSceneManager.h"
#include "Engine/Editor/ContentBrowserPanel.h"
#include "Engine/Editor/AssetBrowserPanel.h"
#include "Engine/Editor/DependencyGraphPanel.h"
#include "Engine/Editor/ScenePanel.h"
#include "Engine/Editor/SceneManagerPanel.h"
#include "Engine/Editor/SceneViewerPanel.h"
#include "Engine/Editor/StatusBar.h"
#include "Engine/Editor/ViewModePanel.h"
#include "Engine/Editor/EditorTools.h"
#include "Engine/Editor/EditorDefs.h"
#include "Engine/Editor/ShaderGraph/ShaderGraphPanel.h"
#include "Engine/Editor/VFXGraph/VFXGraphPanel.h"
    #include "Engine/Editor/VFXGraph/VFXGraphCore.h"
#include "Engine/Editor/VFXGraph/VFXNodeFactory.h"
#include "Engine/Editor/Animation/AnimationEditorPanel.h"
#include "Engine/Editor/Animation/AnimationTimelinePanel.h"
#include "Engine/Editor/Rig/RigSkinPanel.h"
#include "Engine/Editor/Sculpt/SculptPanel.h"
#include "Engine/Editor/UvEditorPanel.h"
#include "Engine/Editor/MaterialGraphPanel.h"
#include "Engine/Core/EventBus.h"
    #include <glm/glm.hpp>
    #include <glm/gtc/type_ptr.hpp>

namespace Engine {

    class Application;
    class SceneHierarchyPanel;
    class InspectorPanel;
    class ConsolePanel;
    class PerformanceWindow;
    class IRenderContext;

    class EngineEditor {
    public:
        EngineEditor();
        ~EngineEditor();

        EngineEditor(const EngineEditor&) = delete;
        EngineEditor& operator=(const EngineEditor&) = delete;

        void Init(Application* app);
        void OnImGui();
        void OnUpdate(float32 dt);

        // ── 面板访问 ──
        MainMenuBar&          GetMenuBar()        { return m_MenuBar; }
        Toolbar&              GetToolbar()        { return m_Toolbar; }
        ViewportPanel&        GetViewport()       { return m_Viewport; }

        // ── 9.347: host viewport config persistence ──
        ViewportConfig CaptureViewportConfig() const {
            return m_Viewport.CaptureConfig();
        }
        bool ApplyViewportConfig(const ViewportConfig& config) {
            return m_Viewport.ApplyConfig(config);
        }
        bool SaveViewportConfigFile(const std::string& filePath) const;
        bool LoadViewportConfigFile(const std::string& filePath);

        // ── 9.355: optional host settings sidecar lifecycle ──
        // Setting a path opts the editor into automatic load during Init()
        // (when the file exists) and save in the destructor. Saving preserves
        // other saved viewports/preset/UI scale.
        void SetViewportSettingsPath(const std::string& filePath) {
            m_ViewportSettingsPath = filePath;
        }
        const std::string& GetViewportSettingsPath() const {
            return m_ViewportSettingsPath;
        }
        bool SaveViewportSettings() const;
        bool LoadViewportSettings();
        bool SaveViewportSettingsFile(const std::string& filePath) const;
        bool LoadViewportSettingsFile(const std::string& filePath);
        EditorSceneManager&   GetSceneManager()   { return m_SceneManager; }
        ContentBrowserPanel&  GetContentBrowser()   { return m_ContentBrowser; }
        AssetBrowserPanel&      GetAssetBrowser()     { return m_AssetBrowser; }
        DependencyGraphPanel& GetDependencyGraph()  { return m_DepGraph; }
        SceneViewerPanel&     GetSceneViewerPanel()   { return m_SceneViewerPanel; }

        EditorState GetEditorState() const { return m_SceneManager.GetState(); }
        bool IsPlaying() const { return m_SceneManager.IsPlaying(); }
        bool IsPaused()  const { return m_SceneManager.IsPaused(); }
        bool IsEditing() const { return m_SceneManager.IsEditing(); }

        void RegisterSceneHierarchy(SceneHierarchyPanel* panel);
        void RegisterInspector(InspectorPanel* panel);
        void RegisterConsole(ConsolePanel* panel)               { m_Console = panel; }
        void RegisterPerformance(PerformanceWindow* window)     { m_Performance = window; }

        /// ── 外部播放接管（GP1-DX S1 双 PIE 合一）──
        /// 启用后菜单/工具栏 Play/Stop 改调宿主提供的回调（如 GP01 内容
        /// 管线），引擎内置 PIE 不再从 UI 可达；Pause/Step 一并隐藏/禁用。
        /// play 返回 false = 未启动，UI 保持 Stopped（非乐观置位）。
        void SetExternalPlayback(std::function<bool()> play,
                                 std::function<void()> stop);

        void SetSelectedObject(std::shared_ptr<class GameObject> obj) { m_SelectedObject = obj; }
        std::shared_ptr<class GameObject> GetSelectedObject() const { return m_SelectedObject.lock(); }

        // ── 统一选择回调（Hierarchy ↔ Inspector ↔ Viewport Gizmo 联动） ──
        void OnSelectionChanged(GameObject* obj);
        /// Multi-select follow-up: the viewport selection set is
        /// authoritative; its primary drives Inspector/gizmo/focus.
        void SyncSelectionFromViewport();

        // ── 场景渲染注入器（由 Application 子类设置，将场景绘制到视口 FBO） ──
        // MRT 单次 Pass：Fragment Shader 同时输出颜色(location=0)和ID(location=1)
        using SceneRenderInjector = std::function<void(const float* viewProj16, const float* camPos3, bool isPicking)>;
        void SetSceneRenderInjector(SceneRenderInjector injector) { m_SceneRenderInjector = std::move(injector); }

    private:
        // P1-c 死代码摘除（GP1-DX 审计 §3.3/§4）：DrawGizmo 为第二套无调用者
        // 的 gizmo 实现（真实 gizmo 由 ViewportPanel 私有状态驱动）；
         // InitDockingLayout 为从未定义的孤儿声明。

         // ── 拥有的面板 ──
        MainMenuBar           m_MenuBar;
        Toolbar               m_Toolbar;
        StatusBar             m_StatusBar;
        ViewportPanel         m_Viewport{"Viewport"};
        EditorSceneManager    m_SceneManager;
        ContentBrowserPanel   m_ContentBrowser;
        AssetBrowserPanel     m_AssetBrowser;
        DependencyGraphPanel  m_DepGraph;
        ScenePanel            m_ScenePanel;           // 统一场景面板（Tab 合并视图）
        SceneManagerPanel     m_SceneManagerPanel;    // 场景管理器（独立窗口）
        SceneViewerPanel      m_SceneViewerPanel;     // 场景查看器（独立窗口）
        ViewModePanel         m_ViewModePanel;

        // ── 工具面板 ──
        ShaderGraph::ShaderGraphPanel m_ShaderGraphPanel;
        ShaderGraph::ShaderGraph      m_ShaderGraph;

        // ── VFX 编辑器 ──
        VFX::VFXGraphPanel m_VFXGraphPanel;
        VFX::VFXGraph      m_VFXGraph;

        // ── 动画编辑器 ──
        Animation::AnimationEditorPanel m_AnimationEditorPanel;
        Animation::AnimationTimelinePanel m_AnimationTimelinePanel;
        Rig::RigSkinPanel m_RigSkinPanel;
        Sculpt::SculptPanel m_SculptPanel;
        UvEditorPanel m_UvEditorPanel;
        MaterialGraphPanel m_MaterialGraphPanel;

        // ── 编辑器工具状态 ──
        // Gizmo/吸附/选择过滤状态归视口（9.301：过滤掩码由 ViewportPanel
        // 持有并编辑）；这里只保留孤立模式的状态机。
        IsolationState  m_Isolation;
        HideState       m_HideState;
        uint32          m_VisMask     = 0xFFFFFFFF;

        // ── 面板可见性 ──
        PanelVisibility m_Visibility;

        // ── 外部注册的引擎面板 ──
        SceneHierarchyPanel* m_SceneHierarchy = nullptr;
        InspectorPanel*      m_Inspector      = nullptr;

        // ── 外部播放接管（GP1-DX S1）──
        std::function<bool()>  m_ExternalPlay;
        std::function<void()>  m_ExternalStop;
        ConsolePanel*        m_Console        = nullptr;
        PerformanceWindow*   m_Performance    = nullptr;

        // ── 布局状态 ──
        // m_DockingInitialized / m_ResetLayoutRequested 此前在此声明却从未被读取或
        // 写入：布局初始化状态实际由 ApplyDefaultLayout 的引导条件
        // （Viewport 未停靠即重建）与 MainMenuBar 自己的 m_ResetLayoutRequested
        // 承担。与已删除的 Draw*Window 同型 —— 零消费者的成员只会误导读者以为
        // 这里有第二套布局状态机。
        bool m_ShowDockingDemo      = false;
        Application* m_App = nullptr;
        std::string m_ViewportSettingsPath; ///< 9.355 opt-in settings sidecar

        std::weak_ptr<class GameObject> m_SelectedObject;

        // 9.332: self-contained entity snapshot clipboard (Ctrl+C / Ctrl+V).
        std::vector<std::string> m_ClipboardEntities;

        // ── EventBus 订阅句柄（RAII 自动取消订阅） ──
        SubscriptionHandle m_PickSubscription;
        SubscriptionHandle m_SceneSwitchSubscription;

        // ── 场景渲染注入器（由 Application 子类设置，用于绘制场景到主视口 FBO） ──
        SceneRenderInjector m_SceneRenderInjector;
    };

} // namespace Engine
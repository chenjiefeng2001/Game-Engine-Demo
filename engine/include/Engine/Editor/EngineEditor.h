#pragma once

/**
 * @file EngineEditor.h
 * @brief 引擎编辑器 — 统一管理所有 UI 面板和菜单的编辑层框架
 *
 * 面板状态收敛到 EngineEditor::Impl（定义于 EngineEditor.cpp），
 * 本头文件只保留轻量声明与必要值类型，避免把全部面板头文件
 * 传递给每个包含者。
 */

#include "Engine/Types.h"
#include "Engine/Editor/EditorDefs.h"
#include "Engine/Editor/EditorSceneManager.h"
#include "Engine/Editor/ViewportConfig.h"

#include <functional>
#include <memory>
#include <string>

namespace Engine {

    class Application;
    class MainMenuBar;
    class Toolbar;
    class ViewportPanel;
    class ContentBrowserPanel;
    class AssetBrowserPanel;
    class DependencyGraphPanel;
    class SceneViewerPanel;
    class SceneHierarchyPanel;
    class InspectorPanel;
    class ConsolePanel;
    class PerformanceWindow;
    class GameObject;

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
        MainMenuBar&          GetMenuBar();
        Toolbar&              GetToolbar();
        ViewportPanel&        GetViewport();

        // ── 9.347: host viewport config persistence ──
        ViewportConfig CaptureViewportConfig() const;
        bool ApplyViewportConfig(const ViewportConfig& config);
        bool SaveViewportConfigFile(const std::string& filePath) const;
        bool LoadViewportConfigFile(const std::string& filePath);

        // ── 9.355: optional host settings sidecar lifecycle ──
        void SetViewportSettingsPath(const std::string& filePath);
        const std::string& GetViewportSettingsPath() const;
        bool SaveViewportSettings() const;
        bool LoadViewportSettings();
        bool SaveViewportSettingsFile(const std::string& filePath) const;
        bool LoadViewportSettingsFile(const std::string& filePath);

        EditorSceneManager&   GetSceneManager();
        ContentBrowserPanel&  GetContentBrowser();
        AssetBrowserPanel&    GetAssetBrowser();
        DependencyGraphPanel& GetDependencyGraph();
        SceneViewerPanel&     GetSceneViewerPanel();

        EditorState GetEditorState() const;
        bool IsPlaying() const;
        bool IsPaused() const;
        bool IsEditing() const;

        void RegisterSceneHierarchy(SceneHierarchyPanel* panel);
        void RegisterInspector(InspectorPanel* panel);
        void RegisterConsole(ConsolePanel* panel);
        void RegisterPerformance(PerformanceWindow* window);

        /// ── 外部播放接管（GP1-DX S1 双 PIE 合一）──
        void SetExternalPlayback(std::function<bool()> play,
                                 std::function<void()> stop);

        void SetSelectedObject(std::shared_ptr<GameObject> obj);
        std::shared_ptr<GameObject> GetSelectedObject() const;

        // ── 统一选择回调（Hierarchy ↔ Inspector ↔ Viewport Gizmo 联动） ──
        void OnSelectionChanged(GameObject* obj);
        void SyncSelectionFromViewport();

        // ── 场景渲染注入器（由 Application 子类设置，将场景绘制到视口 FBO） ──
        using SceneRenderInjector = std::function<void(const float* viewProj16, const float* camPos3, bool isPicking)>;
        void SetSceneRenderInjector(SceneRenderInjector injector);

    private:
        struct Impl;
        std::unique_ptr<Impl> m_Impl;
    };

} // namespace Engine

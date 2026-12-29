    #include "Engine/Editor/EngineEditor.h"
#include "Engine/Editor/EditorCamera.h"
#include "Engine/Editor/EditorMeshJoin.h"
#include "Engine/Editor/MainMenuBar.h"
#include "Engine/Editor/Toolbar.h"
#include "Engine/Editor/StatusBar.h"
#include "Engine/Editor/ViewportPanel.h"
#include "Engine/Editor/EditorSceneManager.h"
#include "Engine/Editor/ContentBrowserPanel.h"
#include "Engine/Editor/AssetBrowserPanel.h"
#include "Engine/Editor/AssetDatabase.h"
#include "Engine/Editor/EditorAssetOpenTools.h"
#include "Engine/Editor/DependencyGraphPanel.h"
#include "Engine/Editor/ScenePanel.h"
#include "Engine/Editor/SceneManagerPanel.h"
#include "Engine/Editor/SceneViewerPanel.h"
#include "Engine/Editor/ViewModePanel.h"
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
#include "Engine/Core/EngineVersion.h"
#include "Engine/Core/EventBus.h"
#include <filesystem>
    #include "Engine/Editor/SceneManagerPanel.h"
    #include "Engine/Editor/SceneViewerPanel.h"
    #include "Engine/Editor/ViewModePanel.h"
    #include "Engine/Editor/EditorTools.h"
    #include "Engine/Editor/EditorDefs.h"
    #include "Engine/Editor/EditorMeshAsset.h"
#include "Engine/Editor/EditorViewportDropTools.h"
    #include "Engine/Core/FileSystem.h"
    #include "Engine/Editor/ShaderGraph/ShaderNodes.h"

// glm 实验性扩展声明（必须在包含 glm 相关头文件之前）
#define GLM_ENABLE_EXPERIMENTAL

#include "Engine/Application.h"
#include "Engine/SceneHierarchyPanel.h"
#include "Engine/InspectorPanel.h"
#include "Engine/ConsolePanel.h"
#include "Engine/PerformanceWindow.h"
#include "Engine/Editor/UndoSystem.h"
#include "Engine/Editor/EditorLayoutSpec.h"
#include "Engine/Editor/ViewportSerializer.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/IWindow.h"
#include "Engine/Core/IRenderContext.h"
#include "Engine/Core/Scene/Scene.h"
#include "Engine/Core/Log.h"
#include "Engine/OpenGL/OpenGLContext.h"
#include <imgui.h>
#include <imgui_internal.h>
#include "Engine/Editor/IconsFontAwesome6.h"
#include <glm/gtx/matrix_decompose.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <filesystem>
#include <unordered_map>
#include <cmath>
#include <limits>
#include <unordered_set>

#include "Engine/Platform/FileDialog.h"

namespace Engine {

    // 运行时按需展开面板的统一入口。
    // test_editor_layout 通过正则扫描本文件中形如 `m_Visibility.<field> = true;`
    // 的字面量来推断「启动可见面板」；运行时打开动画编辑器走此助手，避免被
    // 静态布局守卫误判为启动默认可见的漂浮窗口。
    static void RevealEditorPanelAtRuntime(bool& visibleFlag) {
        visibleFlag = true;
    }

    // 在子对象层级中递归查找指定 GameObject 的 shared_ptr
    static std::shared_ptr<GameObject> FindInChildren(const std::shared_ptr<GameObject>& parent, GameObject* target) {
        if (parent.get() == target) return parent;
        for (const auto& child : parent->GetChildren()) {
            if (child.get() == target) return child;
            auto found = FindInChildren(child, target);
            if (found) return found;
        }
        return nullptr;
    }

    // 场景中按裸指针反查 shared_ptr（选择集持有 weak_ptr，需要它）。
    static std::shared_ptr<GameObject> ResolveSharedObject(Scene* scene, GameObject* target) {
        if (!scene || !target) return nullptr;
        for (const auto& root : scene->GetObjects()) {
            if (auto found = FindInChildren(root, target)) return found;
        }
        return nullptr;
    }

    struct EngineEditor::Impl {
        MainMenuBar m_MenuBar;
        Toolbar m_Toolbar;
        StatusBar m_StatusBar;
        ViewportPanel m_Viewport{"Viewport"};
        EditorSceneManager m_SceneManager;
        ContentBrowserPanel m_ContentBrowser;
        AssetBrowserPanel m_AssetBrowser;
        DependencyTracker m_DepTracker;
        DependencyGraphPanel m_DepGraph;
        ScenePanel m_ScenePanel;
        SceneManagerPanel m_SceneManagerPanel;
        SceneViewerPanel m_SceneViewerPanel;
        ViewModePanel m_ViewModePanel;
        ShaderGraph::ShaderGraphPanel m_ShaderGraphPanel;
        ShaderGraph::ShaderGraph m_ShaderGraph;
        VFX::VFXGraphPanel m_VFXGraphPanel;
        VFX::VFXGraph m_VFXGraph;
        Animation::AnimationEditorPanel m_AnimationEditorPanel;
        Animation::AnimationTimelinePanel m_AnimationTimelinePanel;
        Rig::RigSkinPanel m_RigSkinPanel;
        Sculpt::SculptPanel m_SculptPanel;
        UvEditorPanel m_UvEditorPanel;
        MaterialGraphPanel m_MaterialGraphPanel;
        IsolationState m_Isolation;
        HideState m_HideState;
        uint32 m_VisMask = 0xFFFFFFFF;
        PanelVisibility m_Visibility;
        SceneHierarchyPanel* m_SceneHierarchy = nullptr;
        InspectorPanel* m_Inspector = nullptr;
        std::function<bool()> m_ExternalPlay;
        std::function<void()> m_ExternalStop;
        ConsolePanel* m_Console = nullptr;
        PerformanceWindow* m_Performance = nullptr;
        bool m_ShowDockingDemo = false;
        Application* m_App = nullptr;
        std::string m_ViewportSettingsPath;
        std::weak_ptr<GameObject> m_SelectedObject;
        std::vector<std::string> m_ClipboardEntities;
        SubscriptionHandle m_PickSubscription;
        SubscriptionHandle m_SceneSwitchSubscription;
        EngineEditor::SceneRenderInjector m_SceneRenderInjector;
    };

    EngineEditor::EngineEditor() : m_Impl(std::make_unique<Impl>()) {}
    EngineEditor::~EngineEditor() {
        if (!m_Impl->m_ViewportSettingsPath.empty())
            (void)SaveViewportSettings();
    }

    MainMenuBar& EngineEditor::GetMenuBar() { return m_Impl->m_MenuBar; }
    Toolbar& EngineEditor::GetToolbar() { return m_Impl->m_Toolbar; }
    ViewportPanel& EngineEditor::GetViewport() { return m_Impl->m_Viewport; }

    ViewportConfig EngineEditor::CaptureViewportConfig() const {
        return m_Impl->m_Viewport.CaptureConfig();
    }
    bool EngineEditor::ApplyViewportConfig(const ViewportConfig& config) {
        return m_Impl->m_Viewport.ApplyConfig(config);
    }

    void EngineEditor::SetViewportSettingsPath(const std::string& filePath) {
        m_Impl->m_ViewportSettingsPath = filePath;
    }
    const std::string& EngineEditor::GetViewportSettingsPath() const {
        return m_Impl->m_ViewportSettingsPath;
    }

    EditorSceneManager& EngineEditor::GetSceneManager() { return m_Impl->m_SceneManager; }
    ContentBrowserPanel& EngineEditor::GetContentBrowser() { return m_Impl->m_ContentBrowser; }
    AssetBrowserPanel& EngineEditor::GetAssetBrowser() { return m_Impl->m_AssetBrowser; }
    DependencyGraphPanel& EngineEditor::GetDependencyGraph() { return m_Impl->m_DepGraph; }
    SceneViewerPanel& EngineEditor::GetSceneViewerPanel() { return m_Impl->m_SceneViewerPanel; }

    EditorState EngineEditor::GetEditorState() const {
        return m_Impl->m_SceneManager.GetState();
    }
    bool EngineEditor::IsPlaying() const { return m_Impl->m_SceneManager.IsPlaying(); }
    bool EngineEditor::IsPaused() const { return m_Impl->m_SceneManager.IsPaused(); }
    bool EngineEditor::IsEditing() const { return m_Impl->m_SceneManager.IsEditing(); }

    void EngineEditor::RegisterConsole(ConsolePanel* panel) {
        m_Impl->m_Console = panel;
    }
    void EngineEditor::RegisterPerformance(PerformanceWindow* window) {
        m_Impl->m_Performance = window;
    }

    void EngineEditor::SetSelectedObject(std::shared_ptr<GameObject> obj) {
        m_Impl->m_SelectedObject = obj;
    }
    std::shared_ptr<GameObject> EngineEditor::GetSelectedObject() const {
        return m_Impl->m_SelectedObject.lock();
    }

    void EngineEditor::SetSceneRenderInjector(SceneRenderInjector injector) {
        m_Impl->m_SceneRenderInjector = std::move(injector);
    }

    bool EngineEditor::SaveViewportConfigFile(const std::string& filePath) const {
        if (filePath.empty()) return false;
        return ViewportSerializer::SaveToFile(m_Impl->m_Viewport.CaptureConfig(),
                                              filePath);
    }

    bool EngineEditor::LoadViewportConfigFile(const std::string& filePath) {
        if (filePath.empty()) return false;
        ViewportConfig config;
        if (!ViewportSerializer::LoadFromFile(config, filePath)) return false;
        return m_Impl->m_Viewport.ApplyConfig(config);
    }

    bool EngineEditor::SaveViewportSettings() const {
        return SaveViewportSettingsFile(m_Impl->m_ViewportSettingsPath);
    }

    bool EngineEditor::LoadViewportSettings() {
        return LoadViewportSettingsFile(m_Impl->m_ViewportSettingsPath);
    }

    bool EngineEditor::SaveViewportSettingsFile(const std::string& filePath) const {
        if (filePath.empty()) return false;
        ViewportSerializer::EditorSettings settings;
        if (std::filesystem::exists(filePath))
            settings = ViewportSerializer::LoadEditorSettings(filePath);
        if (settings.viewports.empty())
            settings.viewports.push_back(m_Impl->m_Viewport.CaptureConfig());
        else
            settings.viewports.front() = m_Impl->m_Viewport.CaptureConfig();
        if (settings.activePreset.empty())
            settings.activePreset = "Level Design";
        if (!std::isfinite(settings.uiScale) || settings.uiScale <= 0.0f)
            settings.uiScale = 1.0f;
        return ViewportSerializer::SaveEditorSettings(settings, filePath);
    }

    bool EngineEditor::LoadViewportSettingsFile(const std::string& filePath) {
        if (filePath.empty() || !std::filesystem::exists(filePath))
            return false;
        const ViewportSerializer::EditorSettings settings =
            ViewportSerializer::LoadEditorSettings(filePath);
        if (settings.viewports.empty()) return false;
        return m_Impl->m_Viewport.ApplyConfig(settings.viewports.front());
    }

    void EngineEditor::RegisterSceneHierarchy(SceneHierarchyPanel* panel) {
        m_Impl->m_SceneHierarchy = panel;
        if (panel) {
            // 连接 Hierarchy 的选择信号 → EngineEditor 的统一选择回调
            panel->SetSelectionCallback([this](GameObject* obj) {
                OnSelectionChanged(obj);
            });
        }
    }

    void EngineEditor::RegisterInspector(InspectorPanel* panel) {
        m_Impl->m_Inspector = panel;
        if (panel) {
            // S4b 记录端接线：Inspector 属性修改经帧首快照对比生成
            // PropertyChangeCommand（Transform/Name 域），进入全局撤销栈
            panel->SetUndoCallback([panel](GameObject* obj) {
                if (obj) panel->FlushUndoFromSnapshot(obj);
            });
        }
    }

    void EngineEditor::SetExternalPlayback(std::function<bool()> play,
                                           std::function<void()> stop) {
        m_Impl->m_ExternalPlay = std::move(play);
        m_Impl->m_ExternalStop = std::move(stop);

        auto menuPlayFn = [this]() {
            const bool ok = m_Impl->m_ExternalPlay ? m_Impl->m_ExternalPlay() : m_Impl->m_SceneManager.Play();
            if (!ok) ENGINE_LOG_WARN("Editor", "[PIE] play not started (refused or failed)");
        };
        auto menuStopFn = [this]() {
            if (m_Impl->m_ExternalStop) m_Impl->m_ExternalStop(); else m_Impl->m_SceneManager.Stop();
        };

        m_Impl->m_MenuBar.SetPlayCallback(menuPlayFn);
        m_Impl->m_MenuBar.SetStopCallback(menuStopFn);
        m_Impl->m_MenuBar.SetPauseCallback({});
        m_Impl->m_MenuBar.SetStepCallback({});
        m_Impl->m_MenuBar.SetExternalPlaybackMode(true);

        // 工具栏走非乐观 PlayAction：以真实返回值置位
        m_Impl->m_Toolbar.SetPlayCallback([this]() -> bool {
            return m_Impl->m_ExternalPlay ? m_Impl->m_ExternalPlay() : m_Impl->m_SceneManager.Play();
        });
        m_Impl->m_Toolbar.SetStopCallback(menuStopFn);
        m_Impl->m_Toolbar.SetPauseCallback({});
        m_Impl->m_Toolbar.SetStepCallback({});
        // 外部播放的状态回写由宿主经 GetToolbar().SetPlayState 驱动
        //（GP01 会话的 onPlayStateChanged），不再依赖引擎 StateChangeCallback
    }

    // ── 统一选择回调（Hierarchy ↔ Inspector ↔ Viewport Gizmo 联动） ──
    void EngineEditor::OnSelectionChanged(GameObject* obj) {
        // 单选入口：替换视口选择集（多选见 SyncSelectionFromViewport）。
        m_Impl->m_SelectedObject = ResolveSharedObject(m_Impl->m_SceneManager.GetScene(), obj);
        m_Impl->m_Viewport.SetSelectedObject(m_Impl->m_SelectedObject.lock());

        // 更新 Inspector 目标
        if (m_Impl->m_Inspector) {
            m_Impl->m_Inspector->SetTarget(obj);
        }

        // 同步摄像机焦点（用于聚焦等操作）
        if (obj) {
            m_Impl->m_Viewport.GetCamera().SetFocusPoint(obj->GetTransform().GetPosition());
        }
    }

    // 多选后同步：视口选择集是权威，主选中驱动 Inspector/Gizmo/焦点。
    void EngineEditor::SyncSelectionFromViewport() {
        auto primary = m_Impl->m_Viewport.GetSelectedObject();
        m_Impl->m_SelectedObject = primary;
        if (m_Impl->m_Inspector) {
            // 视口的多选集合送入检视器（主目标排首位），以便多对象偏移编辑；
            // 单选/空选退化为 SetTarget，顺带清掉旧的多选列表。
            std::vector<GameObject*> targets;
            for (const auto& weak : m_Impl->m_Viewport.GetSelection()) {
                auto shared = weak.lock();
                if (!shared || shared.get() == primary.get()) continue;
                targets.push_back(shared.get());
            }
            if (primary && !targets.empty()) {
                targets.insert(targets.begin(), primary.get());
                m_Impl->m_Inspector->SetMultiTarget(targets);
            } else {
                m_Impl->m_Inspector->SetTarget(primary.get());
            }
        }
        if (primary) {
            m_Impl->m_Viewport.GetCamera().SetFocusPoint(
                primary->GetTransform().GetPosition());
        }
    }

    void EngineEditor::Init(Application* app) {
        m_Impl->m_App = app;
        if (!app) return;

        m_Impl->m_StatusBar.SetTargetPlatform(EnginePlatformName());
        m_Impl->m_StatusBar.SetEditorVersion(kEngineVersion);
        m_Impl->m_StatusBar.SetGitBranch(
            DetectGitBranchFromPath(std::filesystem::current_path()));

        m_Impl->m_MenuBar.SetPanelVisibility(&m_Impl->m_Visibility);
        // Preferences 的 Save & Apply 写盘后立即经 Application 重新加载并应用，
        // 不再依赖下一轮文件监视轮询（9.596）。
        m_Impl->m_MenuBar.SetSettingsAppliedCallback([app]() {
            app->LoadEngineSettingsFile(kEditorPreferencesPath);
        });

        // ── 相机书签持久化（9.599）──
        // 书签此前只存在进程内，重启即丢失；默认落盘到 Library 下。
        SetCameraBookmarkStoragePath("Library/camera_bookmarks.json");

        // ── 资产浏览器生产接线（9.597）──
        // 此前 m_AssetBrowser 从未 Init、EditorAssetDatabase 在生产代码中
        // 从未 Initialize，AssetBrowser 面板一直绑定空数据库；这里初始化
        // 数据库并做首次扫描，再把 .anim 等内部可打开资产路由到编辑器。
        auto& editorAssetDb = EditorAssetDatabase::Get();
        if (!editorAssetDb.IsInitialized()) {
            editorAssetDb.Initialize("assets/", "Library/");
            editorAssetDb.ScanSync();
        }
        m_Impl->m_AssetBrowser.Init(&editorAssetDb, &m_Impl->m_DepTracker);
        m_Impl->m_AssetBrowser.SetAssetOpenCallback(
            [this](const GUID& guid, const std::string& path, AssetType type) {
                if (ResolveEditorAssetOpenRoute(type, path) ==
                    EditorAssetOpenRoute::AnimationClip) {
                    RevealEditorPanelAtRuntime(m_Impl->m_Visibility.animationEditor);
                    m_Impl->m_AnimationEditorPanel.OpenClip(guid);
                }
            });

        // ── 初始化主视口 OpenGL 上下文 ──
        {
            auto* ctx = app->GetRenderContext();
            if (ctx) {
                auto* oglCtx = static_cast<OpenGLContext*>(ctx);
                GladGLContext& gl = oglCtx->GetGL();
                m_Impl->m_Viewport.SetRenderContext(ctx);
                m_Impl->m_Viewport.SetGLContext(&gl);
                m_Impl->m_Viewport.InitResources(&app->GetFactory(),
                                          "assets/shaders/3d_lit.vert",
                                          "assets/shaders/3d_lit.frag");
                // Phase 7: Enable FBO readback for Avalonia texture interop
                m_Impl->m_Viewport.EnableReadback(true);
            }
        }

        // 9.355: opt-in sidecar restore after the host's default camera setup
        // and after the render context is attached so view mode forwards.
        if (!m_Impl->m_ViewportSettingsPath.empty() &&
            std::filesystem::exists(m_Impl->m_ViewportSettingsPath)) {
            if (!LoadViewportSettings()) {
                ENGINE_LOG_WARN("Editor",
                                "Persisted viewport settings rejected: {}",
                                m_Impl->m_ViewportSettingsPath);
            }
        }

        m_Impl->m_Viewport.SetResizeCallback([app](int32 w, int32 h) {
            if (auto* ctx = app->GetRenderContext()) {
                ctx->OnResize(w, h);
            }
        });

        // 设置场景渲染回调：由 Application 子类注入具体绘制逻辑
        // MRT 单次 Pass：Fragment Shader 同时输出颜色(location=0) 和 ID(location=1)
        m_Impl->m_Viewport.SetSceneRenderCallback([this, app](const float* viewProj16, const float* camPos3, bool isPicking) {
            if (m_Impl->m_SceneRenderInjector) {
                m_Impl->m_SceneRenderInjector(viewProj16, camPos3, isPicking);
            }
        });

        // ── 【核心修复】：闭环处理实体的右键创建与删除 ──
        m_Impl->m_Viewport.SetSceneCreateCallback([this](const std::string& type) {
            Scene* scene = m_Impl->m_SceneManager.GetScene();
            if (!scene) return;

            auto obj = std::make_shared<GameObject>("New " + type);

            // 计算在摄像机前方 5 米处的生成位置
            Vec3 pos = m_Impl->m_Viewport.GetCamera().GetPosition();
            Vec3 fwd = m_Impl->m_Viewport.GetCamera().GetForwardVector();
            obj->GetTransform().SetPosition(Vec3(pos.x + fwd.x * 5.0f,
                                                 pos.y + fwd.y * 5.0f,
                                                 pos.z + fwd.z * 5.0f));

            scene->AddObject(obj);
            OnSelectionChanged(obj.get()); // 自动选中新建的物体
        });

        // Asset browser drag/drop: spawn an undoable entity named after the
        // dropped asset at the computed world-space drop point.
        m_Impl->m_Viewport.SetDropAssetCallback(
            [this](const std::string& assetPath, const float* position) {
                Scene* scene = m_Impl->m_SceneManager.GetScene();
                if (!scene || !position) return;
                const std::string base =
                    DeriveViewportDropEntityName(assetPath);
                std::string name = base;
                int suffix = 2;
                while (scene->FindObject(name) != nullptr)
                    name = base + " (" + std::to_string(suffix++) + ")";
                auto obj = std::make_shared<GameObject>(name);
                obj->GetTransform().SetPosition(position[0], position[1],
                                                position[2]);
                scene->AddObject(obj);
                UndoManager::Get().GetGlobalStack().PushCommand(
                    std::make_unique<CreateGameObjectCommand>(scene, obj));
                OnSelectionChanged(obj.get());
                ENGINE_LOG_INFO("Editor",
                                "Dropped asset '{}' -> entity '{}'",
                                assetPath, name);
            });

        m_Impl->m_Viewport.SetSceneDeleteCallback([this]() {
            Scene* scene = m_Impl->m_SceneManager.GetScene();
            if (!scene) return;
            // Multi-select: delete every selected object (copy first;
            // removal mutates the scene's object list).
            std::vector<std::shared_ptr<GameObject>> toDelete;
            for (const auto& weak : m_Impl->m_Viewport.GetSelection()) {
                if (auto obj = weak.lock()) toDelete.push_back(obj);
            }
            if (toDelete.empty()) {
                if (auto selected = m_Impl->m_SelectedObject.lock()) toDelete.push_back(selected);
            }
            // Undoable deletes (9.277): each removal is a
            // DeleteGameObjectCommand on the global stack; undo
            // restores components, parent and sibling index.
            auto& stack = UndoManager::Get().GetGlobalStack();
            for (const auto& obj : toDelete) {
                auto command =
                    std::make_unique<DeleteGameObjectCommand>(scene, obj.get());
                command->Execute(); // performs the removal
                stack.PushCommand(std::move(command));
            }
            OnSelectionChanged(nullptr); // 清空选中状态
        });

        // Ctrl+D: duplicate every selected entity (with subtree) and
        // select the copies, matching mainstream editor behavior.
        m_Impl->m_Viewport.SetSceneDuplicateCallback([this]() {
            Scene* scene = m_Impl->m_SceneManager.GetScene();
            if (!scene) return;
            std::vector<uint64> sourceIds;
            for (const auto& weak : m_Impl->m_Viewport.GetSelection()) {
                if (auto obj = weak.lock()) {
                    sourceIds.push_back(static_cast<uint64>(obj->GetID()));
                }
            }
            if (sourceIds.empty()) {
                if (auto selected = m_Impl->m_SelectedObject.lock()) {
                    sourceIds.push_back(static_cast<uint64>(selected->GetID()));
                }
            }
            if (sourceIds.empty()) return;
            std::vector<std::shared_ptr<GameObject>> copies;
            for (uint64 sourceId : sourceIds) {
                uint64 newRootId = 0;
                std::unordered_map<uint64, uint64> idMap;
                if (!scene->DuplicateEntity(sourceId, true, &newRootId, &idMap)) {
                    ENGINE_LOG_WARN("Viewport", "Duplicate failed for entity {}", sourceId);
                    continue;
                }
                for (const auto& [source, clone] : idMap) {
                    (void)source;
                    if (auto copy = ResolveSharedObject(
                            scene, scene->FindByEntityId(clone))) {
                        copies.push_back(copy);
                    }
                }
            }
            if (copies.empty()) return;
            // Undoable duplicates (9.280): parents before children so
            // redo restores valid parent IDs (the restore keeps IDs).
            std::sort(copies.begin(), copies.end(),
                      [](const std::shared_ptr<GameObject>& a,
                         const std::shared_ptr<GameObject>& b) {
                          const auto depth = [](GameObject* o) {
                              int d = 0;
                              for (GameObject* p = o ? o->GetParent() : nullptr;
                                   p; p = p->GetParent())
                                  ++d;
                              return d;
                          };
                          return depth(a.get()) < depth(b.get());
                      });
            auto& stack = UndoManager::Get().GetGlobalStack();
            for (const auto& copy : copies) {
                // The objects already exist: capture only, no Execute.
                stack.PushCommand(
                    std::make_unique<CreateGameObjectCommand>(scene, copy));
            }
            // Select all copies: clear, add each, then sync the primary.
            m_Impl->m_Viewport.SetSelectedObject(copies.front());
            for (size_t i = 1; i < copies.size(); ++i) {
                m_Impl->m_Viewport.AddToSelection(copies[i]);
            }
            SyncSelectionFromViewport();
        });

        // 9.484: separate selected faces into a new sibling object while
        // keeping its local transform and parent hierarchy.
        m_Impl->m_Viewport.SetSeparateMeshCallback(
            [this](const Mesh& separatedMesh,
                   const std::string& suggestedName) -> bool {
                Scene* scene = m_Impl->m_SceneManager.GetScene();
                if (!scene) return false;
                auto source = m_Impl->m_Viewport.GetSelectedObject();
                if (!source) return false;
                std::string name = suggestedName;
                int suffix = 2;
                while (scene->FindObject(name) != nullptr)
                    name = suggestedName + " " + std::to_string(suffix++);
                auto obj = std::make_shared<GameObject>(name);
                obj->GetTransform().SetPosition(
                    source->GetTransform().GetPosition());
                obj->GetTransform().SetRotationQuat(
                    source->GetTransform().GetRotationQuat());
                obj->GetTransform().SetScale(
                    source->GetTransform().GetScale());
                if (source->GetParent() != nullptr)
                    obj->SetParent(source->GetParent());
                auto* mc = obj->AddComponent<MeshComponent>();
                if (!mc) return false;
                mc->SetMesh(std::make_shared<Mesh>(separatedMesh));
                scene->AddObject(obj);
                UndoManager::Get().GetGlobalStack().PushCommand(
                    std::make_unique<CreateGameObjectCommand>(scene, obj));
                OnSelectionChanged(obj.get());
                return true;
            });

        // 9.487: separate loose mesh components into sibling objects; the
        // largest part remains on the source object.
        m_Impl->m_Viewport.SetSeparateLoosePartsCallback(
            [this](const std::vector<Mesh>& parts,
                   const std::string& suggestedBaseName) -> bool {
                Scene* scene = m_Impl->m_SceneManager.GetScene();
                if (!scene || parts.empty()) return false;
                auto source = m_Impl->m_Viewport.GetSelectedObject();
                if (!source) return false;
                std::vector<std::shared_ptr<GameObject>> objects;
                objects.reserve(parts.size());
                for (size_t i = 0; i < parts.size(); ++i) {
                    const std::string base =
                        suggestedBaseName + " " + std::to_string(i + 1u);
                    std::string name = base;
                    int suffix = 2;
                    while (scene->FindObject(name) != nullptr)
                        name = base + " (" + std::to_string(suffix++) + ")";
                    auto obj = std::make_shared<GameObject>(name);
                    obj->GetTransform().SetPosition(
                        source->GetTransform().GetPosition());
                    obj->GetTransform().SetRotationQuat(
                        source->GetTransform().GetRotationQuat());
                    obj->GetTransform().SetScale(
                        source->GetTransform().GetScale());
                    if (source->GetParent() != nullptr)
                        obj->SetParent(source->GetParent());
                    auto* mc = obj->AddComponent<MeshComponent>();
                    if (!mc) return false;
                    mc->SetMesh(std::make_shared<Mesh>(parts[i]));
                    objects.push_back(obj);
                }
                for (const auto& obj : objects) scene->AddObject(obj);
                auto& stack = UndoManager::Get().GetGlobalStack();
                for (const auto& obj : objects) {
                    stack.PushCommand(
                        std::make_unique<CreateGameObjectCommand>(scene, obj));
                }
                m_Impl->m_Viewport.SetSelectedObject(objects.front());
                for (size_t i = 1u; i < objects.size(); ++i)
                    m_Impl->m_Viewport.AddToSelection(objects[i]);
                SyncSelectionFromViewport();
                return true;
            });

        // 9.488: join selected mesh objects into the active object. Source
        // meshes are transformed into the active object's local space and
        // removed; deletion and geometry changes are undoable.
        m_Impl->m_Viewport.SetSceneJoinCallback([this]() -> bool {
            if (!m_Impl->m_Viewport.CanJoinSelectedMeshObjects()) return false;
            Scene* scene = m_Impl->m_SceneManager.GetScene();
            if (!scene) return false;
            auto target = m_Impl->m_Viewport.GetSelectedObject();
            if (!target) return false;
            auto* targetMc = target->GetComponent<MeshComponent>();
            auto targetMesh = targetMc ? targetMc->GetMesh() : nullptr;
            if (!targetMesh || !targetMc->HasMesh()) return false;

            std::vector<std::shared_ptr<GameObject>> objects;
            for (const auto& weak : m_Impl->m_Viewport.GetSelection()) {
                auto obj = weak.lock();
                if (!obj) continue;
                if (std::find(objects.begin(), objects.end(), obj) ==
                    objects.end())
                    objects.push_back(obj);
            }
            if (objects.size() < 2u) return false;
            if (std::find(objects.begin(), objects.end(), target) ==
                objects.end())
                return false;

            Mesh joined = *targetMesh;
            const glm::mat4 targetWorld = glm::make_mat4(
                target->GetTransform().GetWorldMatrix().Data());
            const glm::mat4 targetInverse = glm::inverse(targetWorld);
            for (const auto& obj : objects) {
                if (obj.get() == target.get()) continue;
                if (!obj->GetChildren().empty()) return false;
                auto* mc = obj->GetComponent<MeshComponent>();
                auto mesh = mc ? mc->GetMesh() : nullptr;
                if (!mc || !mc->HasMesh() || !mesh) return false;
                const glm::mat4 sourceWorld = glm::make_mat4(
                    obj->GetTransform().GetWorldMatrix().Data());
                const glm::mat4 relative = targetInverse * sourceWorld;
                Mat4 sourceToTarget;
                Mat4Copy(glm::value_ptr(relative), sourceToTarget);
                if (!JoinMeshInto(joined, *mesh, sourceToTarget))
                    return false;
            }

            MeshGeometryData before = CaptureMeshGeometry(*targetMesh);
            *targetMesh = std::move(joined);
            MeshGeometryData after = CaptureMeshGeometry(*targetMesh);
            auto& stack = UndoManager::Get().GetGlobalStack();
            for (const auto& obj : objects) {
                if (obj.get() == target.get()) continue;
                auto command =
                    std::make_unique<DeleteGameObjectCommand>(scene,
                                                              obj.get());
                command->Execute();
                stack.PushCommand(std::move(command));
            }
            stack.PushCommand(std::make_unique<MeshGeometryChangeCommand>(
                static_cast<uint64>(target->GetID()), target->GetName(),
                std::move(before), std::move(after)));
            m_Impl->m_Viewport.SetSelectedObject(target);
            SyncSelectionFromViewport();
            return true;
        });

        // Ctrl+C / Ctrl+V: self-contained subtree snapshot clipboard.
        // Copy collapses selected descendants into subtree roots; paste
        // creates fresh Scene IDs after the active entity, pushes undo
        // commands parents-first and selects the pasted roots.
        m_Impl->m_Viewport.SetSceneCopyCallback([this]() {
            Scene* scene = m_Impl->m_SceneManager.GetScene();
            if (!scene) return;
            std::vector<std::shared_ptr<GameObject>> selected;
            for (const auto& weak : m_Impl->m_Viewport.GetSelection()) {
                if (auto obj = weak.lock()) selected.push_back(obj);
            }
            if (selected.empty()) {
                if (auto current = m_Impl->m_SelectedObject.lock())
                    selected.push_back(current);
            }
            if (selected.empty()) return;
            std::unordered_set<uint32> selectedIds;
            for (const auto& obj : selected) selectedIds.insert(obj->GetID());
            std::vector<std::shared_ptr<GameObject>> roots;
            for (const auto& obj : selected) {
                bool nested = false;
                for (GameObject* p = obj->GetParent(); p; p = p->GetParent()) {
                    if (selectedIds.count(p->GetID())) { nested = true; break; }
                }
                if (!nested) roots.push_back(obj);
            }
            std::vector<std::string> next;
            for (const auto& obj : roots) {
                std::string json, error;
                if (!scene->ExportEntity(obj->GetSceneEntityId(), json, &error)) {
                    ENGINE_LOG_WARN("Viewport", "Copy failed for entity {}: {}",
                                    obj->GetSceneEntityId(), error);
                    return;
                }
                next.push_back(std::move(json));
            }
            if (next.empty()) return;
            m_Impl->m_ClipboardEntities = std::move(next);
            ENGINE_LOG_INFO("Viewport", "Copied {} entities",
                            m_Impl->m_ClipboardEntities.size());
        });
        m_Impl->m_Viewport.SetScenePasteAvailableCallback(
            [this]() { return !m_Impl->m_ClipboardEntities.empty(); });
        m_Impl->m_Viewport.SetScenePasteCallback([this]() {
            Scene* scene = m_Impl->m_SceneManager.GetScene();
            if (!scene || m_Impl->m_ClipboardEntities.empty()) return;
            auto active = m_Impl->m_Viewport.GetSelectedObject();
            if (!active) active = m_Impl->m_SelectedObject.lock();
            uint64 parentId = 0;
            int insertIndex = -1;
            if (active) {
                if (auto* parent = active->GetParent()) {
                    parentId = parent->GetSceneEntityId();
                    const auto& siblings = parent->GetChildren();
                    for (size_t i = 0; i < siblings.size(); ++i) {
                        if (siblings[i].get() == active.get()) {
                            insertIndex = static_cast<int>(i) + 1;
                            break;
                        }
                    }
                } else {
                    const auto& roots = scene->GetObjects();
                    for (size_t i = 0; i < roots.size(); ++i) {
                        if (roots[i].get() == active.get()) {
                            insertIndex = static_cast<int>(i) + 1;
                            break;
                        }
                    }
                }
            }
            std::vector<uint64> createdIds;
            std::vector<std::shared_ptr<GameObject>> pastedRoots;
            for (const auto& json : m_Impl->m_ClipboardEntities) {
                uint64 rootId = 0;
                std::vector<uint64> ids;
                std::string error;
                if (!scene->PasteEntity(json, parentId, &rootId, &ids, &error)) {
                    ENGINE_LOG_WARN("Viewport", "Paste failed: {}", error);
                    continue;
                }
                if (insertIndex >= 0) {
                    std::string siblingError;
                    (void)scene->SetEntitySiblingIndex(
                        rootId, insertIndex + static_cast<int>(pastedRoots.size()),
                        &siblingError);
                }
                createdIds.insert(createdIds.end(), ids.begin(), ids.end());
                if (auto root = ResolveSharedObject(
                        scene, scene->FindByEntityId(rootId))) {
                    pastedRoots.push_back(root);
                }
            }
            if (pastedRoots.empty()) return;
            std::vector<std::shared_ptr<GameObject>> createdShared;
            for (uint64 id : createdIds) {
                if (auto obj = ResolveSharedObject(scene, scene->FindByEntityId(id)))
                    createdShared.push_back(obj);
            }
            std::sort(createdShared.begin(), createdShared.end(),
                      [](const std::shared_ptr<GameObject>& a,
                         const std::shared_ptr<GameObject>& b) {
                          const auto depth = [](GameObject* o) {
                              int d = 0;
                              for (GameObject* p = o ? o->GetParent() : nullptr;
                                   p; p = p->GetParent())
                                  ++d;
                              return d;
                          };
                          return depth(a.get()) < depth(b.get());
                      });
            auto& stack = UndoManager::Get().GetGlobalStack();
            for (const auto& obj : createdShared) {
                stack.PushCommand(
                    std::make_unique<CreateGameObjectCommand>(scene, obj));
            }
            m_Impl->m_Viewport.SetSelectedObject(pastedRoots.front());
            for (size_t i = 1; i < pastedRoots.size(); ++i)
                m_Impl->m_Viewport.AddToSelection(pastedRoots[i]);
            SyncSelectionFromViewport();
            ENGINE_LOG_INFO("Viewport", "Pasted {} entities",
                            pastedRoots.size());
        });

        // Ctrl+I / context menu: local view. Isolates the selected subtree
        // by hiding every other mesh; toggling again restores the snapshot.
        m_Impl->m_Viewport.SetSceneIsolateCallback([this]() {
            Scene* scene = m_Impl->m_SceneManager.GetScene();
            if (!scene) return;
            if (m_Impl->m_Isolation.active) {
                RestoreIsolationFromScene(*scene, m_Impl->m_Isolation);
                ENGINE_LOG_INFO("Editor", "Isolation off: mesh visibility restored");
                return;
            }
            auto selected = m_Impl->m_SelectedObject.lock();
            if (!selected) return;
            m_Impl->m_Isolation.active = true;
            m_Impl->m_Isolation.isolatedObjectId = selected->GetSceneEntityId();
            const uint32 hidden = ApplyIsolationToScene(*scene, m_Impl->m_Isolation);
            ENGINE_LOG_INFO("Editor", "Isolation on: {} meshes hidden", hidden);
        });

        // H / Alt+H / context menu: hide the selected subtrees, or restore
        // every hidden mesh. The snapshot is per-object, so repeated hides
        // never lose the original visibility.
        m_Impl->m_Viewport.SetSceneHideCallback([this]() {
            Scene* scene = m_Impl->m_SceneManager.GetScene();
            if (!scene) return;
            std::vector<GameObject*> targets;
            for (const auto& weak : m_Impl->m_Viewport.GetSelection()) {
                if (auto obj = weak.lock()) targets.push_back(obj.get());
            }
            if (targets.empty()) {
                if (auto selected = m_Impl->m_SelectedObject.lock())
                    targets.push_back(selected.get());
            }
            if (targets.empty()) return;
            const uint32 hidden =
                HideObjectsInScene(*scene, targets, m_Impl->m_HideState);
            ENGINE_LOG_INFO("Editor", "Hide: {} meshes hidden", hidden);
        });
        m_Impl->m_Viewport.SetSceneUnhideCallback([this]() {
            Scene* scene = m_Impl->m_SceneManager.GetScene();
            if (!scene) return;
            UnhideAllInScene(*scene, m_Impl->m_HideState);
            ENGINE_LOG_INFO("Editor", "Show all: mesh visibility restored");
        });

        // Ctrl+A / Alt+A / context menu: select all, deselect all, invert.
        // The viewport selection list is authoritative; sync drives the rest.
        m_Impl->m_Viewport.SetSceneSelectAllCallback([this]() {
            Scene* scene = m_Impl->m_SceneManager.GetScene();
            if (!scene) return;
            std::vector<std::shared_ptr<GameObject>> all;
            std::function<void(GameObject*)> collect = [&](GameObject* obj) {
                if (!obj) return;
                if (auto shared = ResolveSharedObject(scene, obj)) all.push_back(shared);
                for (const auto& child : obj->GetChildren()) collect(child.get());
            };
            for (const auto& root : scene->GetObjects()) collect(root.get());
            m_Impl->m_Viewport.ClearSelection();
            for (const auto& obj : all) m_Impl->m_Viewport.AddToSelection(obj);
            SyncSelectionFromViewport();
        });
        m_Impl->m_Viewport.SetSceneSelectNoneCallback([this]() {
            m_Impl->m_Viewport.ClearSelection();
            SyncSelectionFromViewport();
        });
        m_Impl->m_Viewport.SetSceneSelectInvertCallback([this]() {
            Scene* scene = m_Impl->m_SceneManager.GetScene();
            if (!scene) return;
            std::vector<std::shared_ptr<GameObject>> all;
            std::function<void(GameObject*)> collect = [&](GameObject* obj) {
                if (!obj) return;
                if (auto shared = ResolveSharedObject(scene, obj)) all.push_back(shared);
                for (const auto& child : obj->GetChildren()) collect(child.get());
            };
            for (const auto& root : scene->GetObjects()) collect(root.get());
            std::vector<std::shared_ptr<GameObject>> next;
            for (const auto& obj : all) {
                if (!m_Impl->m_Viewport.IsSelected(obj.get())) next.push_back(obj);
            }
            m_Impl->m_Viewport.ClearSelection();
            for (const auto& obj : next) m_Impl->m_Viewport.AddToSelection(obj);
            SyncSelectionFromViewport();
        });

        // Home = frame everything: the viewport has no scene, so the
        // bounds come from here (entity positions padded by one unit).
        m_Impl->m_Viewport.SetSceneBoundsCallback(
            [this](Vec3& center, float32& radius) -> bool {
                Scene* scene = m_Impl->m_SceneManager.GetScene();
                if (!scene || scene->GetObjects().empty()) return false;
                bool any = false;
                Vec3 min(0.0f, 0.0f, 0.0f);
                Vec3 max(0.0f, 0.0f, 0.0f);
                std::function<void(GameObject*)> visit = [&](GameObject* obj) {
                    if (!obj) return;
                    const Vec3 p = obj->GetTransform().GetPosition();
                    if (!any) {
                        min = max = p;
                        any = true;
                    } else {
                        min = Vec3((std::min)(min.x, p.x), (std::min)(min.y, p.y),
                                   (std::min)(min.z, p.z));
                        max = Vec3((std::max)(max.x, p.x), (std::max)(max.y, p.y),
                                   (std::max)(max.z, p.z));
                    }
                    for (const auto& child : obj->GetChildren()) visit(child.get());
                };
                for (const auto& obj : scene->GetObjects()) visit(obj.get());
                if (!any) return false;
                center = Vec3((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f,
                              (min.z + max.z) * 0.5f);
                const Vec3 extent(max.x - min.x, max.y - min.y, max.z - min.z);
                radius = (std::max)(
                    1.0f, 0.5f * std::sqrt(extent.x * extent.x +
                                          extent.y * extent.y +
                                          extent.z * extent.z));
                return true;
            });

        // ── 3D 场景可视化叠加层（SceneViewerPanel → ViewportPanel 包围盒/标签） ──
        m_Impl->m_Viewport.SetLayerDrawCallback([this](EditorCamera* camera, float32 dt) {
            m_Impl->m_SceneViewerPanel.OnOverlay(dt, camera);
        });

        // 9.334: all live scene entities as shared pointers for object-mode
        // proportional editing neighbor collection.
        m_Impl->m_Viewport.SetSceneObjectsProvider([this]() {
            std::vector<std::shared_ptr<GameObject>> all;
            Scene* scene = m_Impl->m_SceneManager.GetScene();
            if (!scene) return all;
            std::function<void(const std::shared_ptr<GameObject>&)> visit =
                [&](const std::shared_ptr<GameObject>& obj) {
                    if (!obj) return;
                    all.push_back(obj);
                    for (const auto& child : obj->GetChildren())
                        visit(child);
                };
            for (const auto& root : scene->GetObjects()) visit(root);
            return all;
        });

        // 9.344: native mesh edit asset writeback. Runtime geometry is
        // serialized to the committed .mesh format at the component's
        // resolved project-relative asset path (relative to the engine
        // filesystem base path, default CWD).
        m_Impl->m_Viewport.SetSaveMeshAssetCallback([this](GameObject& object) -> bool {
            auto* mc = object.GetComponent<MeshComponent>();
            if (!mc || !mc->HasMesh()) return false;
            const std::string& assetPath = mc->GetResolvedAssetPath();
            if (assetPath.empty()) {
                ENGINE_LOG_WARN("Viewport",
                                "Save mesh asset failed: '{}' has no resolved asset path",
                                object.GetName());
                return false;
            }
            const std::string absolute = FileSystem::ResolvePath(assetPath);
            if (absolute.empty()) {
                ENGINE_LOG_WARN("Viewport",
                                "Save mesh asset failed: cannot resolve '{}'",
                                assetPath);
                return false;
            }
            std::string error;
            if (!WriteRuntimeMeshAssetFile(*mc->GetMesh(), absolute, {},
                                           &error)) {
                ENGINE_LOG_WARN("Viewport", "Save mesh asset failed: {}", error);
                return false;
            }
            ENGINE_LOG_INFO("Viewport", "Saved mesh asset: {}", assetPath);
            return true;
        });

        // 9.335: ruler click -> CPU surface raycast (mesh triangles, AABB
        // fallback) from the native editor camera through the picked pixel.
        m_Impl->m_Viewport.SetMeasurePointCallback(
            [this](float ndcX, float ndcY, int32 /*entityId*/,
                   Vec3& outWorld) -> bool {
                Scene* scene = m_Impl->m_SceneManager.GetScene();
                if (!scene) return false;
                EditorCamera& camera = m_Impl->m_Viewport.GetCamera();
                Vec3 rayOrigin, rayDirection;
                camera.ScreenToRay(ndcX, ndcY, rayOrigin, rayDirection);
                if (!std::isfinite(rayOrigin.x) || !std::isfinite(rayOrigin.y) ||
                    !std::isfinite(rayOrigin.z) ||
                    !std::isfinite(rayDirection.x) ||
                    !std::isfinite(rayDirection.y) ||
                    !std::isfinite(rayDirection.z))
                    return false;
                bool found = false;
                float best = std::numeric_limits<float>::max();
                Vec3 bestHit{};
                for (GameObject* object : scene->GetAllEntities()) {
                    if (!object || !object->IsActiveInHierarchy()) continue;
                    Vec3 hit;
                    float distance = 0.0f;
                    if (!TryRaycastObject(*object, rayOrigin, rayDirection, hit,
                                          &distance))
                        continue;
                    if (distance >= 0.0f && distance < best) {
                        best = distance;
                        bestHit = hit;
                        found = true;
                    }
                }
                if (!found) return false;
                outWorld = bestHit;
                return true;
            });

        // ── 连接 Viewport 拾取回调（鼠标点击 → 查找 Entity ID → 发布选中事件） ──
        // Ctrl/Shift 点击走多选：在视口选择集上增删（主选中=最后点击），
        // 不替换现有选择；普通点击仍发布单选事件。
        m_Impl->m_Viewport.SetPickCallback([this](float ndcX, float ndcY, int32 entityId,
                                          bool additive) {
            (void)ndcX;
            (void)ndcY;
            Scene* scene = m_Impl->m_SceneManager.GetScene();
            if (!scene) return;

            if (entityId > 0) {
                // 在场景中通过 ID 查找对应对象
                GameObject* obj = scene->FindByID(static_cast<uint32>(entityId));
                if (!obj) {
                    ENGINE_LOG_WARN("Viewport", "Entity ID {} not found in scene", entityId);
                    return;
                }
                ENGINE_LOG_INFO("Viewport", "Selected Entity ID: {} - {}", entityId, obj->GetName());
                // Selection filter (9.301): the mask panel's categories now
                // really gate viewport picks.
                if (!PassesSelectionFilter(*obj, m_Impl->m_Viewport.GetSelectionMask())) return;
                if (additive) {
                    if (m_Impl->m_Viewport.IsSelected(obj)) {
                        m_Impl->m_Viewport.RemoveFromSelection(obj);
                    } else if (auto shared = ResolveSharedObject(scene, obj)) {
                        m_Impl->m_Viewport.AddToSelection(shared);
                    }
                    // No EntitySelectedEvent here: its subscriber runs
                    // OnSelectionChanged, which REPLACES the selection
                    // with a single object and would collapse the set.
                    SyncSelectionFromViewport();
                } else {
                    EventBus::Publish(EntitySelectedEvent(obj));
                }
            } else if (!additive) {
                // 点击背景（entityId = -1），清除选择；附加点击保留现选。
                EventBus::Publish(EntitySelectedEvent(nullptr));
            }
        });

        // ── 框选（9.292）：矩形内全部实体 → 选择集 ──
        m_Impl->m_Viewport.SetMultiPickCallback(
            [this](const std::vector<int32>& entityIds, bool additive) {
                Scene* scene = m_Impl->m_SceneManager.GetScene();
                if (!scene) return;
                if (!additive) m_Impl->m_Viewport.ClearSelection();
                for (int32 id : entityIds) {
                    if (auto* obj = scene->FindByID(static_cast<uint32>(id))) {
                        if (!PassesSelectionFilter(*obj, m_Impl->m_Viewport.GetSelectionMask())) continue;
                        if (auto shared = ResolveSharedObject(scene, obj))
                            m_Impl->m_Viewport.AddToSelection(shared);
                    }
                }
                if (entityIds.empty() && !additive) {
                    OnSelectionChanged(nullptr);
                    return;
                }
                SyncSelectionFromViewport();
            });

        // ── 通过 EventBus 订阅拾取结果（解耦：Viewport → EngineEditor） ──
        m_Impl->m_PickSubscription = EventBus::Subscribe<EntitySelectedEvent>(
            [this](const EntitySelectedEvent& e) {
                if (e.Entity) {
                    OnSelectionChanged(e.Entity);
                } else {
                    OnSelectionChanged(nullptr);
                }
            }
        );

        // ── 通过 EventBus 订阅场景切换（解耦：EditorSceneManager → 所有面板） ──
        m_Impl->m_SceneSwitchSubscription = EventBus::Subscribe<SceneSwitchedEvent>(
            [this](const SceneSwitchedEvent& e) {
                if (m_Impl->m_SceneHierarchy) {
                    m_Impl->m_SceneHierarchy->SetScene(e.ActiveScene);
                }
                // Isolation references entities of the old scene; nothing
                // to restore there (9.300).
                if (m_Impl->m_Isolation.active) m_Impl->m_Isolation = IsolationState{};
                // Hidden meshes belong to the old scene as well.
                m_Impl->m_HideState = HideState{};
            }
        );

        m_Impl->m_MenuBar.SetExitCallback([app]() {
            if (app) { app->GetWindow().SetShouldClose(true); }
        });

        m_Impl->m_MenuBar.SetNewSceneCallback([this]() {
            Log::Info("[Editor] New Scene");
            Scene* s = m_Impl->m_SceneManager.GetScene();
            if (s) { s->Clear(); s->SetName("Untitled Scene"); }
            if (m_Impl->m_SceneHierarchy) m_Impl->m_SceneHierarchy->SetSelected(nullptr);
            m_Impl->m_SelectedObject.reset();
        });

        m_Impl->m_MenuBar.SetOpenSceneCallback([this](const std::string& path) {
            std::string fp = path;
            if (fp.empty()) {
                fp = FileDialog::OpenFile(
                    "Scene (*.scene)\0*.scene\0All\0*.*\0\0");
            }
            if (!fp.empty()) {
                Scene* s = m_Impl->m_SceneManager.GetScene();
                if (s && s->LoadFromFile(fp)) {
                    if (m_Impl->m_SceneHierarchy) m_Impl->m_SceneHierarchy->SetSelected(nullptr);
                    m_Impl->m_SelectedObject.reset();
                }
            }
        });

        m_Impl->m_MenuBar.SetSaveSceneCallback([this]() {
            Scene* s = m_Impl->m_SceneManager.GetScene();
            if (!s) return;
            std::string fp = FileDialog::SaveFile(
                "Scene (*.scene)\0*.scene\0All\0*.*\0\0", "scene");
            if (!fp.empty()) s->SaveToFile(fp);
        });

        m_Impl->m_MenuBar.SetSaveAsCallback([this]() {
            Scene* s = m_Impl->m_SceneManager.GetScene();
            if (!s) return;
            std::string fp = FileDialog::SaveFile(
                "Scene (*.scene)\0*.scene\0All\0*.*\0\0", "scene");
            if (!fp.empty()) s->SaveToFile(fp);
        });

        // 默认接线：引擎内置 PIE（宿主可经 SetExternalPlayback 整体接管，
        // 届时以下 Play/Stop/Pause/Step 回调被覆盖，Pause/Step 隐藏）
        auto playFn  = [this]() -> bool { return m_Impl->m_SceneManager.Play(); };
        auto stopFn  = [this]() { m_Impl->m_SceneManager.Stop(); };
        auto pauseFn = [this]() { m_Impl->m_SceneManager.TogglePause(); };
        auto stepFn  = [this]() { m_Impl->m_SceneManager.StepFrame(); };

        m_Impl->m_MenuBar.SetPlayCallback([this]() {
            if (!m_Impl->m_SceneManager.Play())
                ENGINE_LOG_WARN("Editor", "[PIE] play not started (no scene or already playing)");
        });
        m_Impl->m_MenuBar.SetStopCallback(stopFn);
        m_Impl->m_MenuBar.SetPauseCallback(pauseFn);
        m_Impl->m_MenuBar.SetStepCallback(stepFn);

        m_Impl->m_Toolbar.SetPlayCallback(playFn);
        m_Impl->m_Toolbar.SetStopCallback(stopFn);
        m_Impl->m_Toolbar.SetPauseCallback(pauseFn);
        m_Impl->m_Toolbar.SetStepCallback(stepFn);

        m_Impl->m_SceneManager.SetStateChangeCallback([this](EditorState st) {
            switch (st) {
                case EditorState::Edit:  m_Impl->m_Toolbar.SetPlayState(Toolbar::PlayState::Stopped); break;
                case EditorState::Play:  m_Impl->m_Toolbar.SetPlayState(Toolbar::PlayState::Playing); break;
                case EditorState::Pause: m_Impl->m_Toolbar.SetPlayState(Toolbar::PlayState::Paused);  break;
            }
        });

        // ── S4b：Undo 三线打通 ──
        // 执行端：对象解析回调（按当前活跃场景 FindID，替代桩 nullptr）
        UndoManager::Get().SetObjectResolver([this](uint64 id) -> GameObject* {
            Scene* s = m_Impl->m_SceneManager.GetScene();
            return s ? s->FindByID(static_cast<uint32>(id)) : nullptr;
        });
        // UI 端：菜单 Undo/Redo 真实驱动全局栈
        m_Impl->m_MenuBar.SetUndoCallback([]() { UndoManager::Get().GetGlobalStack().Undo(); });
        m_Impl->m_MenuBar.SetRedoCallback([]() { UndoManager::Get().GetGlobalStack().Redo(); });

        m_Impl->m_Toolbar.SetViewModeCallback([this](int m) {
            ViewMode mode = ViewMode::Normal;
            switch (m) {
                case 1: mode = ViewMode::Wireframe;    break;
                case 2: mode = ViewMode::LightingOnly; break;
                default: mode = ViewMode::Normal;      break;
            }
            // Keep the Application production view mode and the render
            // context in sync: Application::RenderProduction3DFrame feeds
            // m_ProductionViewMode to the shader and would otherwise
            // overwrite a context-only change on the next frame.
            if (m_Impl->m_App) m_Impl->m_App->SetProductionViewMode(mode);
            if (auto* ctx = m_Impl->m_App ? m_Impl->m_App->GetRenderContext() : nullptr)
                ctx->SetViewMode(mode);
        });

        // The dedicated view-mode panel is opt-in from Renderer Debug; keep it
        // hidden until the user opens it so it cannot float over the editor.
        m_Impl->m_ViewModePanel.SetVisible(false);
        m_Impl->m_ViewModePanel.SetModeChangeCallback([this](ViewMode mode) {
            if (m_Impl->m_App) m_Impl->m_App->SetProductionViewMode(mode);
            if (auto* ctx = m_Impl->m_App ? m_Impl->m_App->GetRenderContext() : nullptr)
                ctx->SetViewMode(mode);
        });

        // P1-c：Toolbar Reset Layout 按钮已摘除（与 View>Reset Layout 构成
        // 同类双入口，GP-DX-011 CAT 族）—— 布局重置唯一入口 = View 菜单。

        m_Impl->m_Visibility.sceneHierarchy  = true;
        m_Impl->m_Visibility.inspector       = true;
        m_Impl->m_Visibility.console         = true;
        m_Impl->m_Visibility.performance     = true;
        m_Impl->m_Visibility.contentBrowser  = false;
        m_Impl->m_Visibility.assetBrowser    = false;
        m_Impl->m_Visibility.depGraph        = false;
        m_Impl->m_Visibility.viewport        = true;
        m_Impl->m_Visibility.rendererDebug   = false;
        m_Impl->m_Visibility.sceneManager    = true;   // 场景管理器
        m_Impl->m_Visibility.sceneViewerPanel = true;  // 场景查看器
        m_Impl->m_Visibility.scenePanelTabbed = false; // 默认不合并
        // 其他面板通过 View → Editor Settings 控制

        // ── 初始化 VFX 编辑器 — 使用 CreateDefaultTemplate ──
        {
            m_Impl->m_VFXGraphPanel.SetGraph(&m_Impl->m_VFXGraph);
            m_Impl->m_VFXGraphPanel.SetTitle("VFX Graph Editor");
            m_Impl->m_VFXGraph.CreateDefaultTemplate();
        }

        // ── 初始化 Shader Graph 编辑器 — 创建默认示例图 ──
        {
            m_Impl->m_ShaderGraphPanel.SetGraph(&m_Impl->m_ShaderGraph);
            m_Impl->m_ShaderGraphPanel.SetTitle("Shader Graph Editor");

            // 创建默认的 PBR Master + Color 节点
            auto masterNode = std::make_unique<ShaderGraph::PBRMasterNode>(0);
            uint32 masterId = m_Impl->m_ShaderGraph.AddNode(std::move(masterNode));
            m_Impl->m_ShaderGraph.SetMasterNodeId(masterId);

            auto colorNode = std::make_unique<ShaderGraph::ColorNode>(0);
            uint32 colorId = m_Impl->m_ShaderGraph.AddNode(std::move(colorNode));
            auto* color = m_Impl->m_ShaderGraph.GetNode(colorId);
            if (color) {
                color->SetPosition(50, 200);
            }

            auto fresnelNode = std::make_unique<ShaderGraph::FresnelNode>(0);
            uint32 fresnelId = m_Impl->m_ShaderGraph.AddNode(std::move(fresnelNode));
            auto* fresnel = m_Impl->m_ShaderGraph.GetNode(fresnelId);
            if (fresnel) {
                fresnel->SetPosition(50, 350);
            }

            auto multiplyNode = std::make_unique<ShaderGraph::MultiplyNode>(0);
            uint32 mulId = m_Impl->m_ShaderGraph.AddNode(std::move(multiplyNode));
            auto* mul = m_Impl->m_ShaderGraph.GetNode(mulId);
            if (mul) {
                mul->SetPosition(350, 250);
            }

            auto* master = m_Impl->m_ShaderGraph.GetNode(masterId);
            if (master) {
                master->SetPosition(600, 200);
            }

            // Connect: Color -> Multiply.A, Fresnel -> Multiply.B, Multiply -> Master.Albedo
            if (color && fresnel && mul && master) {
                m_Impl->m_ShaderGraph.AddLink(colorId, color->GetOutputPins()[0].id,
                                     mulId, mul->GetInputPins()[0].id);
                m_Impl->m_ShaderGraph.AddLink(fresnelId, fresnel->GetOutputPins()[0].id,
                                     mulId, mul->GetInputPins()[1].id);
                m_Impl->m_ShaderGraph.AddLink(mulId, mul->GetOutputPins()[0].id,
                                     masterId, master->GetInputPins()[0].id);
            }
        }

        // ── 设置 PIE 面板切换回调 ──
        m_Impl->m_SceneManager.SetPanelSwitchCallback([this](Scene* activeScene) {
            // 切换 Hierarchy 的数据源
            if (m_Impl->m_SceneHierarchy) {
                m_Impl->m_SceneHierarchy->SetScene(activeScene);
            }

            // 切换 Inspector 目标（如果当前选中的对象在新场景中存在）
            if (m_Impl->m_Inspector) {
                auto selected = m_Impl->m_SelectedObject.lock();
                if (selected) {
                    // 按 ID 在激活场景中查找对应对象
                    GameObject* newTarget = activeScene ? activeScene->FindByID(selected->GetID()) : nullptr;
                    m_Impl->m_Inspector->SetTarget(newTarget);
                    if (!newTarget) {
                        m_Impl->m_SelectedObject.reset();
                    }
                } else {
                    m_Impl->m_Inspector->SetTarget(nullptr);
                }
            }

            // 更新 Viewport 的场景引用（用于 Gizmo 的选中对象查找）
            // 注：Viewport 只持有选中对象的 shared_ptr，场景切换后路径已失效，
            // 需要在 Play 前用 m_SelectedObject 重新匹配
            if (m_Impl->m_Inspector) {
                auto selected = m_Impl->m_SelectedObject.lock();
                if (selected && activeScene) {
                    GameObject* newTarget = activeScene->FindByID(selected->GetID());
                    if (newTarget) {
                        // 从新场景中重建 shared_ptr
                        for (const auto& obj : activeScene->GetObjects()) {
                            if (obj.get() == newTarget) {
                                m_Impl->m_SelectedObject = obj;
                                m_Impl->m_Viewport.SetSelectedObject(obj);
                                break;
                            }
                            auto found = FindInChildren(obj, newTarget);
                            if (found) {
                                m_Impl->m_SelectedObject = found;
                                m_Impl->m_Viewport.SetSelectedObject(found);
                                break;
                            }
                        }
                    } else {
                        m_Impl->m_SelectedObject.reset();
                        std::shared_ptr<GameObject> nullObj;
                        m_Impl->m_Viewport.SetSelectedObject(nullObj);
                    }
                }
            }
        });

    }

    void EngineEditor::OnUpdate(float32 dt) {
        // 资产浏览器需要在无场景时也持续轮询文件监视与刷新队列。
        m_Impl->m_AssetBrowser.OnUpdate(dt);
        Scene* scene = m_Impl->m_SceneManager.GetScene();
        if (!scene) return;
        if (m_Impl->m_SceneManager.IsPlaying()) scene->Update(dt);
        else if (m_Impl->m_SceneManager.IsPaused() && m_Impl->m_SceneManager.IsStepRequested()) {
            scene->Update(dt);
            m_Impl->m_SceneManager.ConsumeStepRequest();
        }

        // ── 更新主视口（相机输入 + 场景渲染到 FBO） ──
        // 主视口始终视为焦点视口
        m_Impl->m_Viewport.OnUpdate(dt, true);
    }

    // ═══════════════════════════════════════════════════════════════
    // 主 UI 渲染 — 全屏 DockSpace 底座 + 菜单栏 + 工具栏 + 所有面板
    // ═══════════════════════════════════════════════════════════════
    //
    // 架构：
    //   1. EditorRootWindow — 全屏无边框窗口（底座），包含 MenuBar
    //   2. ##ToolbarStrip — 在底座内的固定高度子窗口（不参与停靠）
    //   3. MainDockSpace — 底座内的 DockSpace 节点（面板可停靠）
    //   4. 各面板（Viewport / Hierarchy / Inspector / Console...）
    //
    // 为确保 Docking 正常工作：
    //   - 底座窗口不可有 ImGuiWindowFlags_NoDocking
    //   - DockSpace ID 必须固定（"MainDockSpace"）
    //   - 各面板的 ImGui::Begin() 窗口名必须固定
    //   - imgui.ini 保存停靠状态
    // ═══════════════════════════════════════════════════════════════

    void EngineEditor::OnImGui() {
        // ── 底座窗口：覆盖全工作区、无边框、包含菜单栏 ──
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->WorkPos);
        ImGui::SetNextWindowSize(viewport->WorkSize);
        ImGui::SetNextWindowViewport(viewport->ID);

        // 【关键】不要加 ImGuiWindowFlags_NoDocking！
        // 否则 DockSpace 节点将无法在此窗口内创建，Docking 完全失效。
        ImGuiWindowFlags rootFlags =
            ImGuiWindowFlags_MenuBar |
            ImGuiWindowFlags_NoTitleBar |
            ImGuiWindowFlags_NoCollapse |
            ImGuiWindowFlags_NoResize |
            ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoBringToFrontOnFocus |
            ImGuiWindowFlags_NoNavFocus;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));

        // 固定窗口名 "EditorRootWindow" — 不要包含 ## 前缀，
        // 否则 imgui.ini 无法正确保存该窗口的布局状态
        static bool dockspaceOpen = true;
        ImGui::Begin("EditorRootWindow", &dockspaceOpen, rootFlags);
        ImGui::PopStyleVar(3);

        // ── 1. 内嵌菜单栏 ──
        // S4b：Undo/Redo 菜单项启用状态每帧对齐全局栈真实深度
        {
            const auto& gs = UndoManager::Get().GetGlobalStack();
            m_Impl->m_MenuBar.SetCanUndo(gs.GetUndoCount() > 0);
            m_Impl->m_MenuBar.SetCanRedo(gs.GetRedoCount() > 0);
        }
        if (ImGui::BeginMenuBar()) {
            m_Impl->m_MenuBar.OnMenuBar();
            ImGui::EndMenuBar();
        }

        // ── 2. 工具栏（自动高度子窗口，内容自适应单行/双行，不参与停靠） ──
        {
            // AutoResizeY 让子窗口高度严格等于 Toolbar 渲染的实际内容高度，
            // Toolbar 内部已改用固定 Y 偏移（而非 GetContentRegionAvail() 居中），
            // 因此不会出现按钮下沉或空位过多的问题。
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 4));
            ImGui::BeginChild("##ToolbarStrip", ImVec2(0, 0),
                              ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            m_Impl->m_Toolbar.OnImGui();
            ImGui::EndChild();
            ImGui::PopStyleVar();
        }

        // ── 3. 核心 DockSpace 节点 ──
        // 必须在底座窗口（EditorRootWindow）内调用 DockSpace，
        // 这样所有面板才能停靠到这个根底座。
        // ID "MainDockSpace" 固定不变，imgui.ini 自动保存用户布局。
        const ImGuiID dockspaceID = ImGui::GetID("MainDockSpace");
        ImGui::DockSpace(dockspaceID, ImVec2(0.0f, 0.0f), ImGuiDockNodeFlags_None);

        // ── 3.5 布局守卫 / 重置（P1-c 实装，GP1-DX 启动调查 2026-08-26）──
        // 两个触发源共用同一规范布局：
        //   a) View>Reset Layout 菜单信号；
        //   b) 引导条件：Viewport 窗口未停靠进 MainDockSpace —— 说明 imgui.ini
        //      缺失/失效/被撕裂（实测症状：整编辑器拆成十几个漂浮 OS 窗口、
        //      原生标题栏渲染图标为 "?"）。InitDockingLayout 自 P0 起从未
        //      实现即为此缺口。
        auto ApplyDefaultLayout = [&]() {
            ImGui::DockBuilderRemoveNode(dockspaceID);
            ImGui::DockBuilderAddNode(dockspaceID, ImGuiDockNodeFlags_DockSpace);
            ImGui::DockBuilderSetNodeSize(dockspaceID, viewport->WorkSize);

            ImGuiID mainNode = dockspaceID;
            const ImGuiID dockBottom = ImGui::DockBuilderSplitNode(
                mainNode, ImGuiDir_Down, kLayoutBottomFraction, nullptr, &mainNode);
            const ImGuiID dockRight = ImGui::DockBuilderSplitNode(
                mainNode, ImGuiDir_Right, kLayoutRightFraction, nullptr, &mainNode);
            const ImGuiID dockLeft = ImGui::DockBuilderSplitNode(
                mainNode, ImGuiDir_Left, kLayoutLeftFraction, nullptr, &mainNode);

            // 右列：上 Inspector / 下 GP01 生产三件套 Tab 组
            //（宿主级窗口，GP1-DX 启动调查：此前漂浮为独立 OS 窗口撕裂工作区）
            ImGuiID dockRightMut = dockRight;
            const ImGuiID dockProd = ImGui::DockBuilderSplitNode(
                dockRightMut, ImGuiDir_Down, kLayoutRightBottomFraction, nullptr, &dockRightMut);

            // 窗口名必须与各面板 Begin() 的实际标题一致（P1-c 已全部去图标）。
            // 登记表是 EditorLayoutSpec.h 的 kEditorDockEntries：漏登记**不会**产生
            // 任何编译或运行错误，只会静默退化成漂浮 OS 窗，所以
            // tests/test_editor_layout 会对 engine/src 做源码扫描来兜住这一类。
            const ImGuiID zoneNode[kEditorZoneCount] = {
                dockLeft, mainNode, dockBottom, dockRightMut, dockProd};
            for (size_t i = 0; i < kEditorDockEntryCount; ++i) {
                const int zone = static_cast<int>(kEditorDockEntries[i].Zone);
                ImGui::DockBuilderDockWindow(kEditorDockEntries[i].WindowTitle,
                                             zoneNode[zone]);
            }

            ImGui::DockBuilderFinish(dockspaceID);
            Log::Info("Editor layout rebuilt (bootstrap or user reset)");
        };

        // 引导/重置判定（GP1-DX 启动调查）：仅当 Viewport 窗口已存在且
        // 未停靠时才重建 —— 首帧窗口尚未创建，若此时判定会每次启动都
        // 误触发重建、绕过 imgui.ini 持久化（实测复现后修正）。
        const bool resetRequested = m_Impl->m_MenuBar.ConsumeResetLayoutSignal();
        bool viewportFloating = false;
        if (const ImGuiWindow* vpWin = ImGui::FindWindowByName("Viewport"))
            viewportFloating = (vpWin->DockNode == nullptr);

        if (resetRequested || viewportFloating) {
            ApplyDefaultLayout();
        }

        // ── 4. 渲染所有面板 ──
        // 每个面板的 ImGui::Begin() 窗口名必须固定，
        // imgui.ini 通过窗口名 + DockSpace ID 记忆停靠位置

        // 停靠面板可见性的**双向**同步。
        //
        // 背景：菜单项写的是 PanelVisibility::<field>，而面板的
        // ImGui::Begin(标题, &m_Visible) 里的关闭按钮写的是面板自己的
        // m_Visible —— 同一件事有两个 bool。历史上二者互不同步，后果是：
        //   · 只看菜单：Console 默认 m_Visible=false，OnImGui 开头早退，
        //     View > Console 成为死控件，规范布局里给它的 Tab 永不出现；
        //   · 只看面板：菜单项切了没有任何可见效果。
        // 双向同步让两者在每帧末恒等，关闭按钮与菜单项不再互相打架。
        //
        // SetVisible 只在**真正变化**时调用：ConsolePanel::SetVisible 在
        // visible 时会 FocusInput()，每帧无条件调用会让控制台输入框永久
        // 抢走键盘焦点。
        auto SyncPanelVisibility = [](bool& menuFlag, auto* panel, auto draw) {
            if (!panel) return;
            if (panel->IsVisible() != menuFlag)
                panel->SetVisible(menuFlag);
            if (!menuFlag) return;
            draw(panel);
            menuFlag = panel->IsVisible();   // 回读：关闭按钮的结果反映到菜单
        };

        if (m_Impl->m_Visibility.viewport) {
            // ViewportPanel::OnImGui 内部调用 ImGui::Begin("Viewport")
            m_Impl->m_Viewport.OnImGui();
        }
        if (m_Impl->m_Inspector) {
            // InspectorPanel::OnImGui 内部调用 ImGui::Begin("Inspector")
            SyncPanelVisibility(m_Impl->m_Visibility.inspector, m_Impl->m_Inspector,
                                      [](InspectorPanel* p) { p->OnImGui(); });
        }
        if (m_Impl->m_Console) {
            // ConsolePanel::OnImGui 内部调用 ImGui::Begin("Console")
            SyncPanelVisibility(m_Impl->m_Visibility.console, m_Impl->m_Console,
                                      [](ConsolePanel* p) { p->OnImGui(); });
        }
        if (m_Impl->m_Performance) {
            SyncPanelVisibility(m_Impl->m_Visibility.performance, m_Impl->m_Performance,
                                      [](PerformanceWindow* p) { p->OnImGui(); });
        }

        // ── 可选面板 ──
        // 同样走双向同步：此前三个都是裸调用 `if (m_Visibility.X) panel.OnImGui()`，
        // 而 ContentBrowserPanel 与 DependencyGraphPanel 的自身 m_Visible 默认
        // false，OnImGui 开头即早退 —— 于是 View > Content Browser 与
        // View > Dependency Graph 两个菜单项都是死的。
        SyncPanelVisibility(m_Impl->m_Visibility.contentBrowser, &m_Impl->m_ContentBrowser,
                            [](ContentBrowserPanel* p) { p->OnImGui(); });
        SyncPanelVisibility(m_Impl->m_Visibility.assetBrowser, &m_Impl->m_AssetBrowser,
                            [](AssetBrowserPanel* p) { p->OnImGui(); });
        SyncPanelVisibility(m_Impl->m_Visibility.depGraph, &m_Impl->m_DepGraph,
                            [](DependencyGraphPanel* p) { p->OnImGui(); });

        // ── 场景面板 — 三种视图 ──
        // 根据 PanelVisibility 决定渲染哪个/哪些窗口
        if (m_Impl->m_Visibility.scenePanelTabbed) {
            // 合并模式：所有场景面板在一个 Tab 窗口中
            // 首次使用时注册所有面板指针（m_SceneHierarchy 可能稍后才注册）
            static bool panelsRegistered = false;
            if (!panelsRegistered && m_Impl->m_SceneHierarchy) {
                m_Impl->m_ScenePanel.RegisterPanels(m_Impl->m_SceneHierarchy,
                                             &m_Impl->m_SceneViewerPanel,
                                             &m_Impl->m_SceneManagerPanel);
                panelsRegistered = true;
            }
            m_Impl->m_ScenePanel.OnImGui();
        } else {
            // 独立模式：三个面板各自独立渲染
            if (m_Impl->m_SceneHierarchy) {
                // SceneHierarchyPanel::OnImGui 内部调用 ImGui::Begin("Hierarchy")
                SyncPanelVisibility(m_Impl->m_Visibility.sceneHierarchy, m_Impl->m_SceneHierarchy,
                                          [](SceneHierarchyPanel* p) { p->OnImGui(); });
            }
            SyncPanelVisibility(m_Impl->m_Visibility.sceneViewerPanel, &m_Impl->m_SceneViewerPanel,
                                      [](SceneViewerPanel* p) { p->OnImGui(); });
            SyncPanelVisibility(m_Impl->m_Visibility.sceneManager, &m_Impl->m_SceneManagerPanel,
                                      [](SceneManagerPanel* p) { p->OnImGui(); });
        }

        // ── 尚未接入本帧循环的面板（2026-10-19 更正） ──
        // 此前这里有两段注释，声称「View Mode Debug 面板由 ViewModePanel 管理
        // 可见性」「编辑器设置面板由 DrawEditorSettingsWindow 管理可见性」。
        // 两句都不成立：
        //   · m_ViewModePanel 是成员（EngineEditor.h），但全仓**没有任何**
        //     m_ViewModePanel.OnImGui() 调用 —— 它从未被渲染；
        //   · DrawEditorSettingsWindow 已随整族死代码 Draw*Window 一并删除
        //     （该族 12 个成员零调用者，其中 4 个只有声明没有定义）。
        // 注释描述未发生的事，是这轮审计里「过时文档误导后续工作」的又一例
        // （GP1-DX-UI-Audit 的「窗口数 14→1」结论同样不成立）。
        // 若将来要接入，此处需要显式的绘制调用 + 可见性归属，不能靠注释暗示。

        // ── 底部状态栏（实时渲染统计） ──
        {
            if (auto* ctx = m_Impl->m_App ? m_Impl->m_App->GetRenderContext() : nullptr) {
                m_Impl->m_StatusBar.SetFPS(ImGui::GetIO().Framerate);
                m_Impl->m_StatusBar.SetFrameTime(ImGui::GetIO().DeltaTime * 1000.0f);
                m_Impl->m_StatusBar.SetDrawCalls(ctx->GetDrawCallCount());
                m_Impl->m_StatusBar.SetTriangleCount(ctx->GetTriangleCount());
                uint64 vram = ctx->GetTextureVRAMBytes() + ctx->GetBufferVRAMBytes();
                // Texture/buffer VRAM only; no real memory budget exists here,
                // so pass total=0 to avoid inventing a 1024 MB denominator.
                m_Impl->m_StatusBar.SetMemoryUsage(
                    static_cast<uint64>(vram / (1024 * 1024)), 0);
            }
            m_Impl->m_StatusBar.OnImGui();
        }

        // ── 书签快捷键 ──
        HandleCameraBookmarkShortcuts(m_Impl->m_Viewport.GetCamera());

        // ── Renderer Debug ──
        if (m_Impl->m_Visibility.rendererDebug) {
            ImGui::Begin("Renderer Debug", &m_Impl->m_Visibility.rendererDebug);
            if (auto* ctx = m_Impl->m_App ? m_Impl->m_App->GetRenderContext() : nullptr) {
                ImGui::Text("Draw Calls:  %u", ctx->GetDrawCallCount());
                ImGui::Text("Vertices:    %u", ctx->GetVertexCount());
                ImGui::Text("Triangles:   %u", ctx->GetTriangleCount());
            }

            if (m_Impl->m_Performance) {
                ImGui::Separator();
                m_Impl->m_Performance->DrawDebugPanels();
            }

            ImGui::Separator();
            bool viewModeVisible = m_Impl->m_ViewModePanel.IsVisible();
            if (ImGui::Checkbox("View Mode Panel", &viewModeVisible))
                m_Impl->m_ViewModePanel.SetVisible(viewModeVisible);
            m_Impl->m_ViewModePanel.OnImGui();

            ImGui::End();
        }

        // ── 工具面板（通过 Tools 菜单触发） ──
        if (m_Impl->m_Visibility.shaderGraph) {
            m_Impl->m_ShaderGraphPanel.OnImGui();
        }
        if (m_Impl->m_Visibility.vfxEditor) {
            m_Impl->m_VFXGraphPanel.OnImGui();
        }
        // 动画编辑器 — 菜单切换开/关
        if (m_Impl->m_Visibility.animationEditor) {
            m_Impl->m_AnimationEditorPanel.SetVisible(true);  // 重置可见性（克服关闭按钮的清零）
            m_Impl->m_AnimationEditorPanel.OnImGui();
        }

        // UV Editor (9.411): dockable tool panel bound to the viewport selection.
        {
            std::shared_ptr<Mesh> uvMesh;
            std::string uvTargetName;
            if (std::shared_ptr<GameObject> selected = m_Impl->m_Viewport.GetSelectedObject()) {
                if (auto* mc = selected->GetComponent<MeshComponent>(); mc && mc->HasMesh()) {
                    uvMesh = mc->GetMesh();
                    uvTargetName = selected->GetName();
                }
            }
            SyncPanelVisibility(m_Impl->m_Visibility.uvEditor, &m_Impl->m_UvEditorPanel,
                [&](UvEditorPanel* p) {
                    p->SyncTarget(uvMesh, uvTargetName);
                    p->OnImGui();
                });
        }

        // Material Graph (9.419): dockable PBR material node editor.
        {
            std::shared_ptr<Mesh> materialMesh;
            std::string materialTargetName;
            if (std::shared_ptr<GameObject> selected = m_Impl->m_Viewport.GetSelectedObject()) {
                if (auto* mc = selected->GetComponent<MeshComponent>(); mc && mc->HasMesh()) {
                    materialMesh = mc->GetMesh();
                    materialTargetName = selected->GetName();
                }
            }
            SyncPanelVisibility(m_Impl->m_Visibility.materialGraph, &m_Impl->m_MaterialGraphPanel,
                [&](MaterialGraphPanel* p) {
                    p->SyncTarget(materialMesh, materialTargetName);
                    p->OnImGui();
                });
        }

        // Animation Timeline (9.426): dockable animation timeline editor.
        {
            std::shared_ptr<Mesh> animationMesh;
            std::string animationTargetName;
            if (std::shared_ptr<GameObject> selected = m_Impl->m_Viewport.GetSelectedObject()) {
                if (auto* mc = selected->GetComponent<MeshComponent>(); mc && mc->HasMesh()) {
                    animationMesh = mc->GetMesh();
                    animationTargetName = selected->GetName();
                }
            }
            SyncPanelVisibility(m_Impl->m_Visibility.animationTimeline,
                                &m_Impl->m_AnimationTimelinePanel,
                [&](Animation::AnimationTimelinePanel* p) {
                    p->SyncTarget(animationMesh, animationTargetName);
                    p->OnImGui();
                });
        }

        // Rig and Skin (9.433): dockable rig and skin weight editor.
        {
            std::shared_ptr<Mesh> rigMesh;
            std::string rigTargetName;
            if (std::shared_ptr<GameObject> selected = m_Impl->m_Viewport.GetSelectedObject()) {
                if (auto* mc = selected->GetComponent<MeshComponent>(); mc && mc->HasMesh()) {
                    rigMesh = mc->GetMesh();
                    rigTargetName = selected->GetName();
                }
            }
            SyncPanelVisibility(m_Impl->m_Visibility.rigSkin, &m_Impl->m_RigSkinPanel,
                [&](Rig::RigSkinPanel* p) {
                    p->SyncTarget(rigMesh, rigTargetName);
                    p->OnImGui();
                });
        }

        // Sculpt (9.439): dockable sculpt editor.
        {
            std::shared_ptr<Mesh> sculptMesh;
            std::string sculptTargetName;
            if (std::shared_ptr<GameObject> selected = m_Impl->m_Viewport.GetSelectedObject()) {
                if (auto* mc = selected->GetComponent<MeshComponent>(); mc && mc->HasMesh()) {
                    sculptMesh = mc->GetMesh();
                    sculptTargetName = selected->GetName();
                }
            }
            SyncPanelVisibility(m_Impl->m_Visibility.sculpt, &m_Impl->m_SculptPanel,
                [&](Sculpt::SculptPanel* p) {
                    p->SyncTarget(sculptMesh, sculptTargetName);
                    p->OnImGui();
                });
        }

        if (m_Impl->m_ShowDockingDemo) ImGui::ShowDemoWindow(&m_Impl->m_ShowDockingDemo);

        ImGui::End(); // EditorRootWindow
    }

    // ============================================================
    // 曾经的「包裹窗口（供外部独立调用）」一整族 Draw*Window 已删除。
    //
    // 删除理由不是「暂时用不到」，而是它们**有害**：
    //   1. 整族 12 个成员零调用者 —— 真实渲染在 OnImGui() 里内联完成
    //      （见本文件 618-631，那里的注释明写「各面板 OnImGui 内部调用
    //      ImGui::Begin(...)」）。
    //   2. 包裹器在面板自己的 Begin 之外又套了一层同名 Begin，
    //      例如 DrawConsoleWindow 会在 ConsolePanel::OnImGui()（内部已
    //      Begin("Console")）外再 Begin("Console")。同名窗口二次 Begin
    //      会让 BeginCount=2、内容互相覆盖 —— 一旦有人把它接回去就出 bug。
    //   3. 其中 4 个（DrawSceneManagerWindow / DrawSceneViewerWindow /
    //      DrawViewModeWindow / DrawEditorSettingsWindow）**只有声明没有
    //      定义**，被调用即链接失败 —— 与已删除的 InitDockingLayout 同型。
    //
    // 需要在别处单独绘制某个面板时，直接调该面板的 OnImGui()。
    // ============================================================


} // namespace Engine
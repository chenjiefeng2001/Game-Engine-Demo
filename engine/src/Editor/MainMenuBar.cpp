#include "Engine/Editor/MainMenuBar.h"
#include "Engine/Core/EngineSettings.h"
#include "Engine/Core/EngineVersion.h"
#include <imgui.h>

namespace Engine {

    void MainMenuBar::OnImGui() {
        if (!ImGui::BeginMainMenuBar()) return;
        OnMenuBar();
        // 右侧状态信息
        // UI 层级审计（GP-DX-011）：窄窗口下 SameLine(Width-160) 会与左侧菜单
        // 重叠 —— 仅在剩余宽度足够容纳文本时绘制，否则跳过。
        const std::string versionLabel =
            FormatEngineVersionLabel("Engine Editor");
        const float labelWidth = ImGui::CalcTextSize(versionLabel.c_str()).x;
        const float menuCursorX = ImGui::GetCursorPosX();
        if (ImGui::GetWindowWidth() - menuCursorX > labelWidth + 16.0f) {
            ImGui::SameLine(ImGui::GetWindowWidth() - labelWidth - 12.0f);
            ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "%s",
                               versionLabel.c_str());
        }
        ImGui::EndMainMenuBar();
    }

    /**
     * @brief 在窗口菜单栏内部渲染菜单（在 BeginMenuBar/EndMenuBar 之间调用）
     *
     * 与 OnImGui() 共享相同的菜单绘制逻辑，但：
     *   - 不调用 BeginMainMenuBar() / EndMainMenuBar()
     *   - 不添加右侧状态文本（由外部窗口决定）
     *   - 适用于全屏 DockSpace 窗口内嵌菜单栏的架构
     */
    void MainMenuBar::OnMenuBar() {
        DrawFileMenu();
        DrawEditMenu();
        DrawSceneMenu();
        DrawViewMenu();
        DrawToolsMenu();
        DrawHelpMenu();

        // ── 持久对话框（菜单关闭后仍需渲染） ──
        DrawPreferencesWindow();

        // ── ImGui 内置调试窗口（由 Tools 菜单触发） ──
        if (m_ShowDemo) {
            ImGui::ShowDemoWindow(&m_ShowDemo);
        }
        if (m_ShowMetrics) {
            ImGui::ShowMetricsWindow(&m_ShowMetrics);
        }
        if (m_ShowStackTool) {
            ImGui::ShowIDStackToolWindow(&m_ShowStackTool);
        }
    }

    // ============================================================
    // File — 文件操作
    // ============================================================

    void MainMenuBar::DrawFileMenu() {
        if (ImGui::BeginMenu("File")) {
            // 快捷键文本已移除（GP1-DX 审计 P1-b）：这些组合键从未注册，
            // 展示未实现的键位属虚假可供性。
            if (ImGui::MenuItem("New Scene")) {
                if (m_NewSceneCallback) m_NewSceneCallback();
            }

            if (ImGui::MenuItem("Open Scene...")) {
                // 回调接受文件路径字符串
                // 实际文件对话框由 EngineEditor 或外部分配的 OpenScenePathCallback 处理
                if (m_OpenSceneCallback) {
                    // 传递空字符串表示"由回调自己打开文件对话框"的约定
                    m_OpenSceneCallback("");
                }
            }

            ImGui::Separator();

            if (ImGui::MenuItem("Save Scene")) {
                if (m_SaveSceneCallback) m_SaveSceneCallback();
            }

            if (ImGui::MenuItem("Save As...")) {
                if (m_SaveAsCallback) m_SaveAsCallback();
            }

            ImGui::Separator();

            if (ImGui::MenuItem("Exit", "Alt+F4")) {
                if (m_ExitCallback) m_ExitCallback();
            }
            ImGui::EndMenu();
        }
    }

    // ============================================================
    // Edit — 编辑操作（撤消/重做 + 偏好设置）
    // ============================================================

    void MainMenuBar::DrawEditMenu() {
        if (ImGui::BeginMenu("Edit")) {
            // Undo/Redo 菜单项的启用状态由 UndoState 驱动
            // EngineEditor 或其他系统通过 SetCanUndo/SetCanRedo 更新
            bool canUndo = m_UndoState.canUndo;
            bool canRedo = m_UndoState.canRedo;

            if (ImGui::MenuItem("Undo", nullptr, false, canUndo)) {
                if (m_UndoCallback) m_UndoCallback();
            }

            if (ImGui::MenuItem("Redo", nullptr, false, canRedo)) {
                if (m_RedoCallback) m_RedoCallback();
            }

            ImGui::Separator();

            if (ImGui::MenuItem("Preferences...")) {
                // 每次打开都重新从磁盘装载并校验，避免显示上次 X 关闭留下的陈旧草稿。
                LoadPreferencesDraft(kEditorPreferencesPath);
                m_ShowPreferences = true;
            }
            ImGui::EndMenu();
        }
    }

    // ============================================================
    // Scene — 场景播放控制
    // ============================================================

    void MainMenuBar::DrawSceneMenu() {
        if (ImGui::BeginMenu("Scene")) {
            // 修复（GP1-DX 审计 P1-b）：移除装饰性快捷键文本 ——
            // 这些键位从未注册；F5 在 EditorDemo 宿主中已被
            // GP01ProductionSession 占用为脚本热重载，展示"F5=Play"
            // 构成误导（GP-DX-007 假阳性教训：不提供虚假可供性）。
            if (ImGui::MenuItem("Play")) {
                if (m_PlayCallback) m_PlayCallback();
            }
            // Pause/Step 仅引擎内置 PIE 提供；外部播放接管模式下隐藏，
            // 防止误入与内容管线并行的第二套播放器（GP-DX-010 R1）
            if (!m_IsExternalPlayback) {
                if (ImGui::MenuItem("Pause")) {
                    if (m_PauseCallback) m_PauseCallback();
                }
            }
            if (ImGui::MenuItem("Stop")) {
                if (m_StopCallback) m_StopCallback();
            }
            if (!m_IsExternalPlayback) {
                ImGui::Separator();
                if (ImGui::MenuItem("Step Frame")) {
                    if (m_StepCallback) m_StepCallback();
                }
            }
            ImGui::EndMenu();
        }
    }

    // ============================================================
    // View — 面板可见性控制 + 布局重置
    // ============================================================

    void MainMenuBar::DrawViewMenu() {
        if (!m_Visibility) return;

        if (ImGui::BeginMenu("View")) {
            // ── 核心面板 ──
            ImGui::MenuItem("Scene Hierarchy",  nullptr, &m_Visibility->sceneHierarchy);
            ImGui::MenuItem("Inspector",         nullptr, &m_Visibility->inspector);
            ImGui::MenuItem("Console",           nullptr, &m_Visibility->console);
            ImGui::MenuItem("Performance",       nullptr, &m_Visibility->performance);
            ImGui::MenuItem("Viewport",          nullptr, &m_Visibility->viewport);

            ImGui::Separator();

            // ── 场景面板组 ──
            // UI 层级审计（GP-DX-011）：此处原有 "Hierarchy (Entity Tree)" 与
            // 核心组 "Scene Hierarchy" 绑定同一 bool —— 同一组件出现在两个
            // 类别中构成重复入口，摘除子菜单内副本。
            if (ImGui::BeginMenu("Scene Panels")) {
                ImGui::MenuItem("Scene Viewer (Runtime)",   nullptr, &m_Visibility->sceneViewerPanel);
                ImGui::MenuItem("Scene Manager (Groups)",   nullptr, &m_Visibility->sceneManager);
                ImGui::Separator();
                ImGui::MenuItem("Merged Tab View",          nullptr, &m_Visibility->scenePanelTabbed);
                ImGui::EndMenu();
            }

            // ── 浏览器面板 ──
            if (ImGui::BeginMenu("Browsers")) {
                ImGui::MenuItem("Content Browser",   nullptr, &m_Visibility->contentBrowser);
                ImGui::MenuItem("Asset Browser",     nullptr, &m_Visibility->assetBrowser);
                ImGui::MenuItem("Dependency Graph",  nullptr, &m_Visibility->depGraph);
                ImGui::EndMenu();
            }

            // ── 调试面板 ──
            ImGui::MenuItem("Renderer Debug", nullptr, &m_Visibility->rendererDebug);

            ImGui::Separator();

            // 布局重置：通过信号机制通知 EngineEditor 消费
            if (ImGui::MenuItem("Reset Layout")) {
                m_ResetLayoutRequested = true;
                // 注意：实际的布局重置由 EngineEditor 在 OnImGui() 中
                // 检查 ConsumeResetLayoutSignal() 后触发
            }
            ImGui::EndMenu();
        }
    }

    // ============================================================
    // Tools — ImGui 内置调试工具
    // ============================================================

    void MainMenuBar::DrawToolsMenu() {
        if (ImGui::BeginMenu("Tools")) {
            // UI 层级审计（GP-DX-011）：内容创作编辑器与 ImGui 内置调试窗口
            // 属不同类别 —— 创作工具在前，ImGui 调试组以分隔线隔离置后
            //（平铺分组，不引入子菜单层级）。
            if (m_Visibility) {
                ImGui::MenuItem("Shader Graph Editor", nullptr, &m_Visibility->shaderGraph);
                ImGui::MenuItem("VFX Editor",          nullptr, &m_Visibility->vfxEditor);
                ImGui::MenuItem("Animation Editor",    nullptr, &m_Visibility->animationEditor);
                ImGui::MenuItem("UV Editor",           nullptr, &m_Visibility->uvEditor);
                ImGui::MenuItem("Material Graph",      nullptr, &m_Visibility->materialGraph);
                ImGui::MenuItem("Animation Timeline",  nullptr, &m_Visibility->animationTimeline);
                ImGui::MenuItem("Rig and Skin",        nullptr, &m_Visibility->rigSkin);
                ImGui::MenuItem("Sculpt",              nullptr, &m_Visibility->sculpt);
            }

            ImGui::Separator();

            // ── Dear ImGui 内置调试工具 ──
            ImGui::MenuItem("ImGui Demo", nullptr, &m_ShowDemo);

            // ImGui Metrics/Debugger（性能分析 + 窗口列表）
            ImGui::MenuItem("Metrics/Debugger", nullptr, &m_ShowMetrics);

            // ImGui Stack Tool（控件堆栈追踪）
            ImGui::MenuItem("Stack Tool", nullptr, &m_ShowStackTool);

            ImGui::EndMenu();
        }
    }

    // ============================================================
    // Help — 关于
    // ============================================================

    void MainMenuBar::DrawHelpMenu() {
        if (ImGui::BeginMenu("Help")) {
            if (ImGui::MenuItem("About")) {
                m_AboutOpenRequested = true;
            }
            ImGui::EndMenu();
        }

        // ── About 弹窗 ──
        // 修复（GP1-DX 审计 P1-b）：OpenPopup 原在 Help 菜单子窗口的 ID 域内
        // 调用，而 BeginPopupModal 在菜单栏根作用域查找 —— 弹窗永不开。
        // 现以标志延迟到 EndMenu 之后的同一作用域触发。
        if (m_AboutOpenRequested) {
            m_AboutOpenRequested = false;
            ImGui::OpenPopup("About Engine");
        }
        if (ImGui::BeginPopupModal("About Engine", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            const std::string productLabel =
                FormatEngineVersionLabel("Game Engine Demo");
            ImGui::Text("%s", productLabel.c_str());
            ImGui::Separator();
            ImGui::Text("Built with OpenGL 4.6 + Dear ImGui");
            ImGui::Text("Libraries:");
            ImGui::BulletText("GLFW — Window & Input");
            ImGui::BulletText("GLAD — OpenGL Loader");
            ImGui::BulletText("glm — Mathematics");
            ImGui::BulletText("box2d — 2D Physics");
            ImGui::BulletText("Jolt Physics — 3D Physics");
            ImGui::BulletText("OpenAL Soft — 3D Audio");
            ImGui::BulletText("spdlog — Logging");
            ImGui::BulletText("stb — Image Loading");
            ImGui::BulletText("Dear ImGui — Editor UI");
            ImGui::BulletText("ImGuizmo — Transform Gizmo");
            ImGui::BulletText("nlohmann/json — Serialization");
            ImGui::Separator();
            if (ImGui::Button("Close", ImVec2(120, 0))) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }

    // ============================================================
    // Preferences — 偏好设置窗口
    // ============================================================

    void MainMenuBar::DrawPreferencesWindow() {
        if (!m_ShowPreferences) return;

        const bool open = ImGui::Begin(
            "Preferences", &m_ShowPreferences, ImGuiWindowFlags_AlwaysAutoResize);
        if (open) {
            auto& gfx = m_PendingPreferences.graphics;
            auto& audio = m_PendingPreferences.audio;
            auto& physics = m_PendingPreferences.physics;

            ImGui::Text("Engine Settings");

            // ── Graphics 设置 ──
            if (ImGui::CollapsingHeader("Graphics", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Indent();

                ImGui::InputInt("Window Width",  &gfx.windowWidth);
                ImGui::InputInt("Window Height", &gfx.windowHeight);
                ImGui::Checkbox("Fullscreen", &gfx.fullscreen);
                ImGui::InputInt("Fullscreen Monitor", &gfx.fullscreenMonitor);
                ImGui::Checkbox("VSync",      &gfx.vsync);
                ImGui::InputInt("Target FPS", &gfx.targetFPS);
                ImGui::InputInt("Draw Call Limit", &gfx.drawCallLimit);
                ImGui::SliderFloat("Render Scale", &gfx.renderScale, 0.25f, 2.0f, "%.2f");
                ImGui::SliderFloat("Exposure", &gfx.exposure, 0.05f, 16.0f, "%.2f");
                ImGui::Checkbox("Enable PostFX", &gfx.enablePostFX);
                ImGui::InputInt("Shadow Map Size", &gfx.shadowMapSize);
                ImGui::InputInt("MSAA Samples", &gfx.msaaSamples);
                ImGui::InputInt("Shadow Cascades", &gfx.shadowCascades);
                ImGui::SliderFloat("Shadow Distance", &gfx.shadowDistance, 0.0f, 500.0f, "%.0f");

                ImGui::Unindent();
            }

            // ── Audio 设置 ──
            if (ImGui::CollapsingHeader("Audio", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Indent();

                ImGui::SliderFloat("Master Volume", &audio.masterVolume, 0.0f, 1.0f, "%.2f");
                ImGui::SliderFloat("Music Volume",  &audio.musicVolume, 0.0f, 1.0f, "%.2f");
                ImGui::SliderFloat("SFX Volume",    &audio.sfxVolume, 0.0f, 1.0f, "%.2f");
                ImGui::InputInt("Audio Channels",   &audio.audioChannels);
                ImGui::Checkbox("Muted", &audio.muted);

                ImGui::Unindent();
            }

            // ── Physics 设置 ──
            if (ImGui::CollapsingHeader("Physics", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Indent();

                ImGui::InputInt("Velocity Iterations", &physics.velocityIterations);
                ImGui::InputInt("Position Iterations", &physics.positionIterations);
                ImGui::SliderFloat("Gravity Scale", &physics.gravityScale, 0.0f, 10.0f, "%.2f");
                ImGui::SliderFloat("Fixed Timestep", &physics.fixedTimestep,
                                   1.0f / 240.0f, 0.1f, "%.4f");
                ImGui::SliderInt("Max Catch-up Steps", &physics.maxCatchUpSteps, 0, 16);

                ImGui::Unindent();
            }

            ImGui::Separator();

            // ── 操作按钮 ──
            if (ImGui::Button("Save & Apply")) {
                if (ApplyPendingPreferences(kEditorPreferencesPath)) {
                    m_ShowPreferences = false;
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Restore Defaults")) {
                EngineSettings defaults;
                defaults.RestoreDefaults();
                m_PendingPreferences = LoadEditorPreferencesDraft(defaults);
                m_PreferencesStatus = "Defaults restored - click Save & Apply to persist.";
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) {
                m_ShowPreferences = false;
                m_PreferencesStatus.clear();
            }

            if (!m_PreferencesStatus.empty()) {
                ImGui::TextDisabled("%s", m_PreferencesStatus.c_str());
            }
        }
        ImGui::End();

        // 标题栏 X 关闭同样丢弃草稿与状态，下次打开重新装载。
        if (!m_ShowPreferences) m_PreferencesStatus.clear();
    }

    bool MainMenuBar::LoadPreferencesDraft(const std::string& path) {
        EngineSettings settings;
        const bool loaded = settings.Load(path);
        m_PendingPreferences = LoadEditorPreferencesDraft(settings);
        m_PreferencesStatus.clear();
        return loaded;
    }

    bool MainMenuBar::ApplyPendingPreferences(const std::string& path) {
        EngineSettings settings;
        (void)settings.Load(path);
        const EditorPreferencesDraft clean =
            ApplyEditorPreferencesDraft(settings, m_PendingPreferences);
        if (!settings.Save(path)) {
            m_PreferencesStatus = "Failed to save engine_settings.json";
            return false;
        }
        m_PendingPreferences = clean;
        m_PreferencesStatus.clear();
        if (m_SettingsAppliedCallback) m_SettingsAppliedCallback();
        return true;
    }

} // namespace Engine

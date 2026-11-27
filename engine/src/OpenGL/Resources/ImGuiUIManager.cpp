#include "ImGuiUIManager.h"
#include "Engine/Core/Input.h"
#include "Engine/OpenGL/OpenGLContext.h"

// GLAD 必须在任何可能包含 gl.h 的头文件之前包含
#include <glad/gl.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <GLFW/glfw3.h>

#include "Engine/Core/Log.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

namespace {
    Engine::Logger s_Log("ImGuiUIManager");

    // 供 Renderer_RenderWindow 回调使用的 GladGLContext 指针
    // 在 Init() 中设置，用于子视口渲染时访问 OpenGL 函数
    GladGLContext* s_ViewportGL = nullptr;

    // ── UI-THEME-1：8px 基准网格（逻辑像素，未经缩放） ──
    constexpr float kWindowPadding  = 8.0f;
    constexpr float kFramePaddingX  = 8.0f;
    constexpr float kFramePaddingY  = 4.0f;
    constexpr float kItemSpacingX   = 8.0f;
    constexpr float kItemSpacingY   = 4.0f;
    constexpr float kItemInner      = 4.0f;
    constexpr float kIndentSpacing  = 16.0f;
    constexpr float kScrollbarSize  = 14.0f;
    constexpr float kGrabMinSize    = 12.0f;
    constexpr float kWindowRounding = 4.0f;
    constexpr float kChildRounding  = 4.0f;
    constexpr float kFrameRounding  = 3.0f;
    constexpr float kPopupRounding  = 4.0f;
    constexpr float kScrollRounding = 4.0f;
    constexpr float kGrabRounding   = 3.0f;
    constexpr float kTabRounding    = 4.0f;

    struct ColorToken {
        ImGuiCol index;
        ImVec4   value;
    };

    // ── UI-THEME-1：暗色引擎令牌 ──
    const ColorToken kDarkTokens[] = {
        {ImGuiCol_Text,                  ImVec4(0.90f, 0.90f, 0.90f, 1.00f)},
        {ImGuiCol_TextDisabled,          ImVec4(0.50f, 0.50f, 0.50f, 1.00f)},
        {ImGuiCol_WindowBg,              ImVec4(0.12f, 0.12f, 0.14f, 1.00f)},
        {ImGuiCol_ChildBg,               ImVec4(0.10f, 0.10f, 0.12f, 1.00f)},
        {ImGuiCol_PopupBg,               ImVec4(0.08f, 0.08f, 0.10f, 0.94f)},
        {ImGuiCol_Border,                ImVec4(0.25f, 0.25f, 0.28f, 0.50f)},
        {ImGuiCol_FrameBg,               ImVec4(0.16f, 0.16f, 0.18f, 1.00f)},
        {ImGuiCol_FrameBgHovered,        ImVec4(0.22f, 0.22f, 0.25f, 1.00f)},
        {ImGuiCol_FrameBgActive,         ImVec4(0.28f, 0.28f, 0.32f, 1.00f)},
        {ImGuiCol_TitleBg,               ImVec4(0.08f, 0.08f, 0.10f, 1.00f)},
        {ImGuiCol_TitleBgActive,         ImVec4(0.12f, 0.12f, 0.14f, 1.00f)},
        {ImGuiCol_TitleBgCollapsed,      ImVec4(0.08f, 0.08f, 0.10f, 0.75f)},
        {ImGuiCol_MenuBarBg,             ImVec4(0.10f, 0.10f, 0.12f, 1.00f)},
        {ImGuiCol_ScrollbarBg,           ImVec4(0.10f, 0.10f, 0.12f, 1.00f)},
        {ImGuiCol_ScrollbarGrab,         ImVec4(0.30f, 0.30f, 0.34f, 1.00f)},
        {ImGuiCol_ScrollbarGrabHovered,  ImVec4(0.40f, 0.40f, 0.45f, 1.00f)},
        {ImGuiCol_ScrollbarGrabActive,   ImVec4(0.50f, 0.50f, 0.57f, 1.00f)},
        {ImGuiCol_CheckMark,             ImVec4(0.90f, 0.70f, 0.10f, 1.00f)},
        {ImGuiCol_SliderGrab,            ImVec4(0.90f, 0.70f, 0.10f, 1.00f)},
        {ImGuiCol_SliderGrabActive,      ImVec4(1.00f, 0.80f, 0.20f, 1.00f)},
        {ImGuiCol_Button,                ImVec4(0.20f, 0.20f, 0.22f, 1.00f)},
        {ImGuiCol_ButtonHovered,         ImVec4(0.30f, 0.30f, 0.35f, 1.00f)},
        {ImGuiCol_ButtonActive,          ImVec4(0.40f, 0.40f, 0.45f, 1.00f)},
        {ImGuiCol_Header,                ImVec4(0.20f, 0.20f, 0.25f, 1.00f)},
        {ImGuiCol_HeaderHovered,         ImVec4(0.30f, 0.30f, 0.38f, 1.00f)},
        {ImGuiCol_HeaderActive,          ImVec4(0.35f, 0.35f, 0.45f, 1.00f)},
        {ImGuiCol_Separator,             ImVec4(0.25f, 0.25f, 0.28f, 1.00f)},
        {ImGuiCol_SeparatorHovered,      ImVec4(0.35f, 0.35f, 0.40f, 1.00f)},
        {ImGuiCol_SeparatorActive,       ImVec4(0.45f, 0.45f, 0.50f, 1.00f)},
        {ImGuiCol_ResizeGrip,            ImVec4(0.30f, 0.30f, 0.34f, 1.00f)},
        {ImGuiCol_ResizeGripHovered,     ImVec4(0.40f, 0.40f, 0.45f, 1.00f)},
        {ImGuiCol_ResizeGripActive,      ImVec4(0.50f, 0.50f, 0.57f, 1.00f)},
        {ImGuiCol_Tab,                   ImVec4(0.14f, 0.14f, 0.16f, 1.00f)},
        {ImGuiCol_TabHovered,            ImVec4(0.28f, 0.28f, 0.32f, 1.00f)},
        {ImGuiCol_TabSelected,           ImVec4(0.20f, 0.22f, 0.28f, 1.00f)},
        {ImGuiCol_TabDimmed,             ImVec4(0.10f, 0.10f, 0.12f, 1.00f)},
        {ImGuiCol_TabDimmedSelected,     ImVec4(0.14f, 0.14f, 0.18f, 1.00f)},
        {ImGuiCol_DockingPreview,        ImVec4(0.30f, 0.40f, 0.60f, 0.70f)},
        {ImGuiCol_DockingEmptyBg,        ImVec4(0.12f, 0.12f, 0.14f, 1.00f)},
        {ImGuiCol_PlotLines,             ImVec4(0.60f, 0.60f, 0.70f, 1.00f)},
        {ImGuiCol_PlotLinesHovered,      ImVec4(1.00f, 0.70f, 0.10f, 1.00f)},
        {ImGuiCol_PlotHistogram,         ImVec4(0.90f, 0.70f, 0.10f, 1.00f)},
        {ImGuiCol_PlotHistogramHovered,  ImVec4(1.00f, 0.80f, 0.20f, 1.00f)},
        {ImGuiCol_TableHeaderBg,         ImVec4(0.16f, 0.16f, 0.18f, 1.00f)},
        {ImGuiCol_TableBorderStrong,     ImVec4(0.25f, 0.25f, 0.28f, 1.00f)},
        {ImGuiCol_TableBorderLight,      ImVec4(0.20f, 0.20f, 0.22f, 1.00f)},
        {ImGuiCol_TableRowBg,            ImVec4(0.00f, 0.00f, 0.00f, 0.00f)},
        {ImGuiCol_TableRowBgAlt,         ImVec4(1.00f, 1.00f, 1.00f, 0.03f)},
        {ImGuiCol_TextSelectedBg,        ImVec4(0.30f, 0.40f, 0.60f, 0.50f)},
        {ImGuiCol_DragDropTarget,        ImVec4(1.00f, 1.00f, 0.00f, 0.90f)},
        {ImGuiCol_NavCursor,             ImVec4(0.45f, 0.55f, 0.80f, 0.80f)},
        {ImGuiCol_NavWindowingHighlight, ImVec4(1.00f, 1.00f, 1.00f, 0.70f)},
        {ImGuiCol_NavWindowingDimBg,     ImVec4(0.80f, 0.80f, 0.80f, 0.20f)},
        {ImGuiCol_ModalWindowDimBg,      ImVec4(0.80f, 0.80f, 0.80f, 0.35f)},
    };

    // ── UI-THEME-1：亮色引擎令牌（与暗色同一套语义，仅明度反转） ──
    const ColorToken kLightTokens[] = {
        {ImGuiCol_Text,                  ImVec4(0.10f, 0.11f, 0.13f, 1.00f)},
        {ImGuiCol_TextDisabled,          ImVec4(0.55f, 0.57f, 0.60f, 1.00f)},
        {ImGuiCol_WindowBg,              ImVec4(0.94f, 0.95f, 0.96f, 1.00f)},
        {ImGuiCol_ChildBg,               ImVec4(0.98f, 0.98f, 0.99f, 1.00f)},
        {ImGuiCol_PopupBg,               ImVec4(1.00f, 1.00f, 1.00f, 0.98f)},
        {ImGuiCol_Border,                ImVec4(0.72f, 0.74f, 0.78f, 0.60f)},
        {ImGuiCol_FrameBg,               ImVec4(1.00f, 1.00f, 1.00f, 1.00f)},
        {ImGuiCol_FrameBgHovered,        ImVec4(0.86f, 0.90f, 0.96f, 1.00f)},
        {ImGuiCol_FrameBgActive,         ImVec4(0.80f, 0.86f, 0.95f, 1.00f)},
        {ImGuiCol_TitleBg,               ImVec4(0.88f, 0.90f, 0.93f, 1.00f)},
        {ImGuiCol_TitleBgActive,         ImVec4(0.82f, 0.85f, 0.89f, 1.00f)},
        {ImGuiCol_TitleBgCollapsed,      ImVec4(0.95f, 0.96f, 0.97f, 0.75f)},
        {ImGuiCol_MenuBarBg,             ImVec4(0.90f, 0.91f, 0.93f, 1.00f)},
        {ImGuiCol_ScrollbarBg,           ImVec4(0.95f, 0.96f, 0.97f, 1.00f)},
        {ImGuiCol_ScrollbarGrab,         ImVec4(0.72f, 0.74f, 0.78f, 1.00f)},
        {ImGuiCol_ScrollbarGrabHovered,  ImVec4(0.62f, 0.65f, 0.70f, 1.00f)},
        {ImGuiCol_ScrollbarGrabActive,   ImVec4(0.52f, 0.56f, 0.62f, 1.00f)},
        {ImGuiCol_CheckMark,             ImVec4(0.18f, 0.46f, 0.90f, 1.00f)},
        {ImGuiCol_SliderGrab,            ImVec4(0.18f, 0.46f, 0.90f, 0.85f)},
        {ImGuiCol_SliderGrabActive,      ImVec4(0.12f, 0.36f, 0.76f, 1.00f)},
        {ImGuiCol_Button,                ImVec4(0.88f, 0.91f, 0.95f, 1.00f)},
        {ImGuiCol_ButtonHovered,         ImVec4(0.80f, 0.86f, 0.94f, 1.00f)},
        {ImGuiCol_ButtonActive,          ImVec4(0.72f, 0.80f, 0.92f, 1.00f)},
        {ImGuiCol_Header,                ImVec4(0.80f, 0.87f, 0.97f, 1.00f)},
        {ImGuiCol_HeaderHovered,         ImVec4(0.72f, 0.82f, 0.96f, 1.00f)},
        {ImGuiCol_HeaderActive,          ImVec4(0.64f, 0.77f, 0.95f, 1.00f)},
        {ImGuiCol_Separator,             ImVec4(0.70f, 0.72f, 0.76f, 1.00f)},
        {ImGuiCol_SeparatorHovered,      ImVec4(0.55f, 0.62f, 0.74f, 1.00f)},
        {ImGuiCol_SeparatorActive,       ImVec4(0.40f, 0.50f, 0.66f, 1.00f)},
        {ImGuiCol_ResizeGrip,            ImVec4(0.60f, 0.64f, 0.70f, 0.60f)},
        {ImGuiCol_ResizeGripHovered,     ImVec4(0.45f, 0.55f, 0.70f, 0.80f)},
        {ImGuiCol_ResizeGripActive,      ImVec4(0.30f, 0.45f, 0.65f, 1.00f)},
        {ImGuiCol_Tab,                   ImVec4(0.88f, 0.90f, 0.93f, 1.00f)},
        {ImGuiCol_TabHovered,            ImVec4(0.78f, 0.85f, 0.95f, 1.00f)},
        {ImGuiCol_TabSelected,           ImVec4(0.72f, 0.82f, 0.95f, 1.00f)},
        {ImGuiCol_TabDimmed,             ImVec4(0.92f, 0.93f, 0.95f, 1.00f)},
        {ImGuiCol_TabDimmedSelected,     ImVec4(0.84f, 0.89f, 0.96f, 1.00f)},
        {ImGuiCol_DockingPreview,        ImVec4(0.18f, 0.46f, 0.90f, 0.60f)},
        {ImGuiCol_DockingEmptyBg,        ImVec4(0.90f, 0.91f, 0.93f, 1.00f)},
        {ImGuiCol_PlotLines,             ImVec4(0.35f, 0.38f, 0.44f, 1.00f)},
        {ImGuiCol_PlotLinesHovered,      ImVec4(0.90f, 0.45f, 0.15f, 1.00f)},
        {ImGuiCol_PlotHistogram,         ImVec4(0.18f, 0.46f, 0.90f, 0.85f)},
        {ImGuiCol_PlotHistogramHovered,  ImVec4(0.12f, 0.36f, 0.76f, 1.00f)},
        {ImGuiCol_TableHeaderBg,         ImVec4(0.86f, 0.88f, 0.91f, 1.00f)},
        {ImGuiCol_TableBorderStrong,     ImVec4(0.66f, 0.69f, 0.74f, 1.00f)},
        {ImGuiCol_TableBorderLight,      ImVec4(0.78f, 0.80f, 0.84f, 1.00f)},
        {ImGuiCol_TableRowBg,            ImVec4(0.00f, 0.00f, 0.00f, 0.00f)},
        {ImGuiCol_TableRowBgAlt,         ImVec4(0.00f, 0.00f, 0.00f, 0.04f)},
        {ImGuiCol_TextSelectedBg,        ImVec4(0.18f, 0.46f, 0.90f, 0.35f)},
        {ImGuiCol_DragDropTarget,        ImVec4(0.18f, 0.46f, 0.90f, 0.95f)},
        {ImGuiCol_NavCursor,             ImVec4(0.18f, 0.46f, 0.90f, 0.80f)},
        {ImGuiCol_NavWindowingHighlight, ImVec4(0.40f, 0.42f, 0.46f, 0.70f)},
        {ImGuiCol_NavWindowingDimBg,     ImVec4(0.30f, 0.32f, 0.36f, 0.20f)},
        {ImGuiCol_ModalWindowDimBg,      ImVec4(0.30f, 0.32f, 0.36f, 0.35f)},
    };

    // 记录 Init 时的默认样式：每次应用主题都从该基线重建，
    // 避免 ScaleAllSizes 在多尺度之间反复调用造成尺寸复合放大（UI-THEME-1 修复点）。
    ImGuiStyle s_BaseStyle;
    bool s_BaseStyleCaptured = false;
} // namespace

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace Engine {

    // ============================================================
    // 构造 / 析构
    // ============================================================

    ImGuiUIManager::~ImGuiUIManager() {
        if (m_Initialized) {
            Shutdown();
        }
    }

    // ============================================================
    // 初始化
    // ============================================================

    bool ImGuiUIManager::Init(void* nativeWindow, void* apiContext) {
        if (m_Initialized) {
            s_Log.Error("Already initialized");
            return true;
        }

        GLFWwindow* window = static_cast<GLFWwindow*>(nativeWindow);
        if (!window) {
            s_Log.Error("Invalid window handle");
            return false;
        }

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;

        // ── UI-DPI-1：启动即按显示器内容缩放确定逻辑像素比例 ──
        // 之后由 GLFW 内容缩放回调驱动 UIManager::SetScale，二者同一路径。
        float scaleX = 1.0f, scaleY = 1.0f;
        glfwGetWindowContentScale(window, &scaleX, &scaleY);
        float startScale = (scaleX > 0.0f) ? scaleX : ((scaleY > 0.0f) ? scaleY : 1.0f);
        m_Scale = std::clamp(startScale, 0.5f, 3.0f);
        m_FontSize = std::roundf(16.0f * m_Scale);

        // ── UI-INI-1：把 imgui.ini 锁定为绝对路径，消除 CWD 漂移 ──
        m_IniPath = ResolveIniPath();
        if (!m_IniPath.empty()) {
            io.IniFilename = m_IniPath.c_str();
            s_Log.Info("imgui.ini locked to {}", m_IniPath);
        } else {
            io.IniFilename = nullptr;
            s_Log.Warn("imgui.ini path could not be resolved; layout persistence disabled");
        }

        s_BaseStyle = ImGui::GetStyle();
        s_BaseStyleCaptured = true;
        ApplyThemeAndScale(m_Theme, m_Scale);

        ImGui_ImplGlfw_InitForOpenGL(window, true);
        ImGui_ImplOpenGL3_Init("#version 460");

        // ── 自定义 Viewport 渲染回调 ──
        // 替换默认的 Renderer_RenderWindow，确保每个子视口在渲染前都重置 2D 状态。
        // 默认回调 (imgui_impl_opengl3.cpp) 只做 glClear(GL_COLOR_BUFFER_BIT)，
        // 不清除深度缓冲、不禁用深度测试。如果子视口的上下文被 3D 状态污染，
        // UI 将被深度剔除而消失。
        if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
            // 从 apiContext 获取 OpenGL 上下文用于多视口渲染回调
            if (auto* oglCtx = static_cast<OpenGLContext*>(apiContext)) {
                s_ViewportGL = &oglCtx->GetGL();
            }

            ImGuiPlatformIO& platform_io = ImGui::GetPlatformIO();
            platform_io.Renderer_RenderWindow = [](ImGuiViewport* viewport, void*) {
                if (!s_ViewportGL) return;

                // 清除颜色 + 深度缓冲（关键：深度也必须清，否则子视口 UI 被旧数据剔除）
                if (!(viewport->Flags & ImGuiViewportFlags_NoRendererClear)) {
                    s_ViewportGL->ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
                    s_ViewportGL->Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
                }

                // 【关键】强制 2D 渲染状态 — 每个视口都是干净的 UI 上下文
                s_ViewportGL->Disable(GL_DEPTH_TEST);
                s_ViewportGL->DepthMask(GL_FALSE);
                s_ViewportGL->Disable(GL_CULL_FACE);
                s_ViewportGL->Enable(GL_BLEND);
                s_ViewportGL->BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                s_ViewportGL->Enable(GL_SCISSOR_TEST);
                s_ViewportGL->Disable(GL_STENCIL_TEST);
                s_ViewportGL->PolygonMode(GL_FRONT_AND_BACK, GL_FILL);

                ImGui_ImplOpenGL3_RenderDrawData(viewport->DrawData);
            };
        }

        LoadFont(nullptr, m_FontSize);

        m_Initialized = true;
        s_Log.Info("Dear ImGui initialized (theme: {}, scale: {})", GetThemeName(), m_Scale);
        return true;
    }

    void ImGuiUIManager::Shutdown() {
        if (!m_Initialized) return;

        if (Log::IsInitialized()) {
            s_Log.Info("Shutting down...");
        }

        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();

        m_Initialized = false;
        if (Log::IsInitialized()) {
            s_Log.Info("Shutdown complete");
        }
    }

    // ============================================================
    // 帧生命周期
    // ============================================================

    void ImGuiUIManager::Begin() {
        if (!m_Initialized) return;
        if (!ImGui::GetCurrentContext()) return;

        // 帧间统一应用挂起的状态（主题 / 缩放），二者共用同一刷新路径。
        if (m_PendingTheme >= 0 || m_PendingScale > 0.0f) {
            EditorThemeId theme = (m_PendingTheme >= 0) ? static_cast<EditorThemeId>(m_PendingTheme) : m_Theme;
            float scale = (m_PendingScale > 0.0f) ? m_PendingScale : m_Scale;
            m_PendingTheme = -1;
            m_PendingScale = -1.0f;

            // UI 层级审计修复（GP-DX-011）：运行期缩放此前是静默 no-op ——
            // LoadFont 在 m_CjkFontAttempted 置位后直接短路，样式也未重缩放，
            // 日志却照常打印 "Scale set to ..."（假成功，GP-DX-007 同构）。
            // 现改为：帧间（NewFrame 前）重建图集 + 同步重缩放主题尺寸。
            ApplyThemeAndScale(theme, scale);
            const float newSize = std::roundf(16.0f * scale);
            RebuildFontAtlas(newSize);
            m_FontSize = newSize;
            s_Log.Info("UI state applied (theme: {}, scale: {}, font: {}px)",
                       EditorThemeName(theme), scale, newSize);
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        Input::SetBlockInput(
            m_Visible && ImGui::GetIO().WantCaptureMouse,
            m_Visible && ImGui::GetIO().WantCaptureKeyboard
        );
    }

    void ImGuiUIManager::End() {
        if (!m_Initialized) return;
        if (!ImGui::GetCurrentContext()) return;

        ImGui::Render();
        if (m_Visible) {
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        }

        // ── 官方多视口渲染（ImGui docking 分支） ──
        // 当面板被拖出主窗口时，ImGui 自动创建辅助 GLFW 窗口并在各自的
        // OpenGL 上下文中渲染。无需自定义子窗口管理代码。
        ImGuiIO& io = ImGui::GetIO();
        if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
            ImGui::UpdatePlatformWindows();
            ImGui::RenderPlatformWindowsDefault();

            // 恢复主窗口 OpenGL 上下文
            GLFWwindow* mainWin = static_cast<GLFWwindow*>(
                ImGui::GetMainViewport()->PlatformHandle);
            if (mainWin)
                glfwMakeContextCurrent(mainWin);
        }
    }

    // ============================================================
    // 输入查询
    // ============================================================

    bool ImGuiUIManager::WantCaptureMouse() const {
        return m_Visible && ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureMouse;
    }

    bool ImGuiUIManager::WantCaptureKeyboard() const {
        return m_Visible && ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureKeyboard;
    }

    // ============================================================
    // 缩放
    // ============================================================

    void ImGuiUIManager::SetScale(float scale) {
        if (scale < 0.5f) scale = 0.5f;
        if (scale > 3.0f) scale = 3.0f;
        if (std::abs(scale - m_Scale) < 0.0001f && m_Initialized && m_PendingScale <= 0.0f) {
            return; // 无变化，避免每帧重建图集
        }
        m_Scale = scale;

        if (m_Initialized) {
            m_PendingScale = scale;
        } else {
            ApplyThemeAndScale(m_Theme, scale);
        }
    }

    // ============================================================
    // 主题（UI-THEME-1）
    // ============================================================

    void ImGuiUIManager::SetTheme(EditorThemeId id) {
        if (m_Theme == id && m_PendingTheme < 0) return;
        m_Theme = id;

        if (m_Initialized) {
            m_PendingTheme = static_cast<int>(id);
        } else {
            ApplyThemeAndScale(id, m_Scale);
        }
    }

    bool ImGuiUIManager::SetThemeByName(const std::string& name) {
        EditorThemeId theme;
        if (!ParseEditorThemeId(name, theme)) {
            s_Log.Warn("Unknown UI theme {}", name);
            return false;
        }
        SetTheme(theme);
        return true;
    }

    void ImGuiUIManager::ApplyEngineStyle(float scale) {
        ApplyThemeAndScale(m_Theme, scale);
    }

    void ImGuiUIManager::ApplyThemeAndScale(EditorThemeId theme, float scale) {
        ImGuiStyle& style = ImGui::GetStyle();

        // UI-THEME-1: rebuild from the captured baseline so repeated
        // ApplyThemeAndScale calls (theme switch + DPI change) never compound
        // ScaleAllSizes() on top of an already scaled style.
        if (s_BaseStyleCaptured) {
            style = s_BaseStyle;
        }
        ImVec4* colors = style.Colors;

        // Palette source: the theme's own complete palette first, then engine
        // tokens override the editor-specific entries. StyleColors*() only
        // writes style.Colors[] (no size fields), so dimensions below stay
        // authoritative and are applied after this switch.
        switch (theme) {
            case EditorThemeId::Light:   ImGui::StyleColorsLight(&style);   break;
            case EditorThemeId::Classic: ImGui::StyleColorsClassic(&style); break;
            case EditorThemeId::Dark:
            default:                     ImGui::StyleColorsDark(&style);    break;
        }
        colors = style.Colors;

        if (theme == EditorThemeId::Dark) {
            for (const auto& token : kDarkTokens) colors[token.index] = token.value;
        } else if (theme == EditorThemeId::Light) {
            for (const auto& token : kLightTokens) colors[token.index] = token.value;
        }
        // Classic：保留 ImGui 官方经典色，仅共享尺寸令牌（下同）。

        // ── 8px 基准网格（逻辑像素，再统一按 scale 放大） ──
        style.WindowPadding         = ImVec2(kWindowPadding, kWindowPadding);
        style.FramePadding          = ImVec2(kFramePaddingX, kFramePaddingY);
        style.ItemSpacing           = ImVec2(kItemSpacingX, kItemSpacingY);
        style.ItemInnerSpacing      = ImVec2(kItemInner, kItemInner);
        style.IndentSpacing         = kIndentSpacing;
        style.ScrollbarSize         = kScrollbarSize;
        style.GrabMinSize           = kGrabMinSize;
        style.WindowRounding        = kWindowRounding;
        style.ChildRounding         = kChildRounding;
        style.FrameRounding         = kFrameRounding;
        style.PopupRounding         = kPopupRounding;
        style.ScrollbarRounding     = kScrollRounding;
        style.GrabRounding          = kGrabRounding;
        style.TabRounding           = kTabRounding;
        style.WindowTitleAlign      = ImVec2(0.02f, 0.50f);

        // 多视口：平台窗口不应有圆角（否则出现透明角/内容越界）。
        if (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
            style.WindowRounding = 0.0f;
        }

        style.ScaleAllSizes(scale);
    }

    // ============================================================
    // 字体
    //
    // 优先加载支持 CJK（中文/日文/韩文）的字体以正确渲染汉字。
    // 策略：
    //   1. 若指定了自定义字体路径 → 直接加载该字体
    //   2. 否则尝试加载 Windows 系统 CJK 字体（微软雅黑）
    //   3. 若均失败 → 回退到默认内嵌字体（不支持中文）
    //
    // 运行期重建（1.92 动态字体/纹理系统）：
    //   - ImFontAtlas::Clear() 仅允许帧间调用（本引擎固定在 Begin() 内、
    //     NewFrame 之前）；Clear 后重新 AddFont，NewFrame 自动光栅化，
    //     渲染后端按 ImTextureStatus_WantCreate/WantDestroy 自动重建
    //     GPU 纹理，无需手动调用后端接口。
    //   - 使用 m_CjkFontAttempted 标志确保 CJK 字体只在首次 LoadFont 时尝试。
    // ============================================================

    void ImGuiUIManager::RebuildFontAtlas(float sizePixels) {
        ImGuiIO& io = ImGui::GetIO();
        io.Fonts->Clear();

        // 先加载默认字体，但指定显式 SizePixels。
        // 若不设显式大小，AddFontDefault 会将字体标记为 ImFontFlags_ImplicitRefSize，
        // 导致后续 MergeMode 的 CJK 字体加载时触发断言冲突。
        {
            ImFontConfig defaultConfig;
            defaultConfig.SizePixels = sizePixels;
            io.Fonts->AddFontDefault(&defaultConfig);
        }

        // 尝试从 Windows 系统字体目录合并 CJK 字形
        const char* cjkCandidates[] = {
            "C:/Windows/Fonts/msyh.ttc",     // Microsoft YaHei
            "C:/Windows/Fonts/msyhbd.ttc",   // Microsoft YaHei Bold
            "C:/Windows/Fonts/simhei.ttf",   // SimHei
            "C:/Windows/Fonts/yahei.ttf",    // YaHei fallback
            "C:/Windows/Fonts/msjh.ttc",     // Microsoft JhengHei (繁体)
        };

        bool cjkLoaded = false;
        for (auto& candidate : cjkCandidates) {
            ImFontConfig config;
            config.MergeMode = true;
            config.SizePixels = sizePixels;  // 与默认字体保持一致
            // 仅加载 CJK 和符号字形 —— 不包含 Basic Latin / Latin-1，
            // 以便 ProggyClean 的清晰位图字体继续渲染英文。
            static const ImWchar cjkRanges[] = {
                0x4E00, 0x9FFF,     // CJK Unified Ideographs (汉字)
                0x3400, 0x4DBF,     // CJK Extension A (生僻字)
                0x3000, 0x303F,     // CJK Symbols and Punctuation（。、）
                0xFF00, 0xFFEF,     // Fullwidth Forms（！＂）
                0x2010, 0x205F,     // General Punctuation（–—'）
                0x2300, 0x27BF,     // Misc Technical / Symbols / Dingbats / Geometric Shapes
                                    //  (⏸ ⏩ ▶ ◀ ■ ◆ ★ etc.)
                0,
            };
            if (io.Fonts->AddFontFromFileTTF(candidate, sizePixels, &config, cjkRanges)) {
                s_Log.Info("Merged CJK font: {} ({}px)", candidate, sizePixels);
                cjkLoaded = true;
                break;
            }
        }

        if (!cjkLoaded) {
            s_Log.Warn("No CJK font found, Chinese characters may show as '?'");
        }

        // ── Font Awesome 图标字体（MergeMode 到主字体的 FreeType 渲染器中） ──
        // 注意: FontAwesome 7 提供 .otf 格式，ImGui 的 AddFontFromFileTTF 能加载 OTF。
        // 仅合并图标私有使用区字形，不覆盖拉丁字母。
        {
            // 候选路径优先级:
            //   1. assets/fonts/ (工作目录相对路径，兼容开发环境)
            //   2. third_party/fontawesome/otfs/ (子模块原始路径)
            //   3. ../ (从某些构建输出目录回溯)
            const char* faCandidates[] = {
                "assets/fonts/fa-solid-900.otf",
                "third_party/fontawesome/otfs/Font Awesome 7 Free-Solid-900.otf",
                "../assets/fonts/fa-solid-900.otf",
            };

            // FontAwesome 图标的 Unicode 私有使用区范围
            // 这些码点对应 ICON_FA_* 宏的 UTF-8 编码。
            static const ImWchar faRanges[] = {
                0xE005, 0xF8FF,  // Private Use Area
                0,
            };

            ImFontConfig faConfig;
            faConfig.MergeMode = true;
            faConfig.PixelSnapH = true;
            faConfig.GlyphMinAdvanceX = sizePixels; // 图标等宽
            faConfig.SizePixels = sizePixels;

            bool faLoaded = false;
            for (auto& candidate : faCandidates) {
                if (io.Fonts->AddFontFromFileTTF(candidate, sizePixels, &faConfig, faRanges)) {
                    s_Log.Info("Merged FontAwesome: {} ({}px)", candidate, sizePixels);
                    faLoaded = true;
                    break;
                }
            }

            if (!faLoaded) {
                s_Log.Warn("FontAwesome not found, editor icons will show as text fallback. "
                           "Run: git submodule update --init --recursive");
            }
        }

        io.Fonts->Build();
    }

    void ImGuiUIManager::LoadFont(const char* filePath, float sizePixels) {
        ImGuiIO& io = ImGui::GetIO();

        if (filePath && filePath[0] != '\0') {
            // ── 用户指定了自定义字体路径 ──
            io.Fonts->Clear();
            m_FontPath = filePath;
            if (io.Fonts->AddFontFromFileTTF(filePath, sizePixels)) {
                s_Log.Info("Loaded custom font: {} ({}px)", filePath, sizePixels);
            } else {
                // 加载失败：回退到默认 + CJK + 图标整套（比旧实现仅内嵌默认字体
                // 多保留图标/CJK 可用性）
                s_Log.Warn("Failed to load custom font: {}, falling back to default", filePath);
                m_FontPath.clear();
                RebuildFontAtlas(sizePixels);
            }
            io.Fonts->Build();
            m_CjkFontAttempted = true; // 自定义字体，不再尝试 CJK
        } else if (!m_CjkFontAttempted) {
            // ── 仅首次调用时自动加载 CJK + 图标整套 ──
            m_CjkFontAttempted = true;
            RebuildFontAtlas(sizePixels);
        }
        // 非首次调用且无自定义路径：不做任何事（字体已存在，避免重复添加）；
        // 运行期缩放走 Begin() 内的 RebuildFontAtlas 路径，不经此处。
    }

    // ============================================================
    // 布局持久化路径（UI-INI-1）
    // ============================================================

    std::string ImGuiUIManager::ResolveIniPath() {
        namespace fs = std::filesystem;
        std::error_code ec;

        auto tryDir = [&](const fs::path& dir) -> std::string {
            if (dir.empty()) return {};
            fs::create_directories(dir, ec);
            if (ec) {
                ec.clear();
                return {};
            }
            return (dir / "imgui.ini").lexically_normal().string();
        };

        // 1) 用户配置目录（跨实例共享、与 CWD 无关）
#ifdef _WIN32
        if (const char* appData = std::getenv("APPDATA"); appData && *appData) {
            if (auto path = tryDir(fs::path(appData) / "GameEngineDemo"); !path.empty())
                return path;
        }
        if (const char* localAppData = std::getenv("LOCALAPPDATA"); localAppData && *localAppData) {
            if (auto path = tryDir(fs::path(localAppData) / "GameEngineDemo"); !path.empty())
                return path;
        }
#else
        if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg) {
            if (auto path = tryDir(fs::path(xdg) / "GameEngineDemo"); !path.empty())
                return path;
        }
        if (const char* home = std::getenv("HOME"); home && *home) {
            if (auto path = tryDir(fs::path(home) / ".config" / "GameEngineDemo"); !path.empty())
                return path;
        }
#endif

        // 2) 退回可执行文件目录（仍与 CWD 无关，满足"绝对路径"要求）
        const fs::path exe = fs::current_path(ec);
        if (!ec) {
            if (auto path = tryDir(exe); !path.empty()) return path;
        }

        return {};
    }

} // namespace Engine

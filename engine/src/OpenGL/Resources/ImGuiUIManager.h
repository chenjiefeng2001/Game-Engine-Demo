#pragma once

/**
 * @file ImGuiUIManager.h
 * @brief ImGui UI 管理器实现 — OpenGL 后端的 Dear ImGui 生命周期管理
 *
 * 实现 IUIManager 接口，封装 Dear ImGui 在 OpenGL 4.6 + GLFW3 上的初始化、
 * 帧管理、字体、缩放、引擎主题等。
 *
 * 多窗口支持：通过 ImGuiConfigFlags_DockingEnable + ViewportsEnable
 * 启用官方多视口功能（ImGui docking 分支），面板可拖出主窗口成为独立 OS 窗口。
 *
 * 主题（UI-THEME-1）：
 *   - 三套主题（Dark / Light / Classic）是**唯一真源**的调色板表；
 *   - 命令、缩放、DPI 变化都走同一条 ApplyThemeAndScale 路径；
 *   - 禁止任何调用方直接用 ImGui::StyleColors* 覆写状态。
 */

#include "Engine/Core/IUIManager.h"
#include "Engine/Core/EditorTheme.h"
#include <string>
#include <memory>

namespace Engine {

    class ImGuiUIManager : public IUIManager {
    public:
        ImGuiUIManager() = default;
        ~ImGuiUIManager() override;

        ImGuiUIManager(const ImGuiUIManager&) = delete;
        ImGuiUIManager& operator=(const ImGuiUIManager&) = delete;

        // ── IUIManager 接口 ──

        bool Init(void* nativeWindow, void* apiContext) override;
        void Shutdown() override;
        bool IsInitialized() const override { return m_Initialized; }

        void Begin() override;
        void End() override;

        void SetVisible(bool visible) override { m_Visible = visible; }
        bool IsVisible() const override        { return m_Visible; }
        void ToggleVisibility() override       { m_Visible = !m_Visible; }

        bool WantCaptureMouse() const override;
        bool WantCaptureKeyboard() const override;

        void SetScale(float scale) override;
        // ── 主题名入口（IUIManager，UI-THEME-1 单点） ──
        bool SetThemeByName(const std::string& name) override;
        std::string GetThemeNameString() const override { return EditorThemeName(m_Theme); }
        float GetScale() const override { return m_Scale; }

        // ── 主题（UI-THEME-1） ──

        /** 切换主题；运行期由 Begin() 在帧间与缩放一起应用。 */
        void SetTheme(EditorThemeId id);
        EditorThemeId GetTheme() const { return m_Theme; }
        const char* GetThemeName() const { return EditorThemeName(m_Theme); }

        void LoadFont(const char* path, float size);
        const std::string& GetFontPath() const { return m_FontPath; }
        float GetFontSize() const { return m_FontSize; }

        /** 当前生效的 imgui.ini 绝对路径（空 = 未初始化）。 */
        const std::string& GetIniPath() const { return m_IniPath; }

        /** 由 DPI 回调驱动的自动缩放：与手动 SetScale 同一路径。 */
        void OnContentScaleChanged(float scale) { SetScale(scale); }

    private:
        /** 单点应用入口：主题调色板 + 8px 基准网格 + 整体缩放。 */
        void ApplyThemeAndScale(EditorThemeId theme, float scale);

        /** 兼容旧调用名：等价于 ApplyThemeAndScale(m_Theme, scale)。 */
        void ApplyEngineStyle(float scale);

        /** 以指定像素尺寸重建整套字体图集（默认字形 + CJK 合并 + FontAwesome 合并）。
         *  仅允许在帧间（Begin 内 NewFrame 之前）调用 —— ImFontAtlas::Clear
         *  禁止在帧中调用；1.92 动态纹理系统会在随后渲染时自动重建 GPU 纹理。 */
        void RebuildFontAtlas(float sizePixels);

        /** 解析 imgui.ini 的绝对路径（用户配置目录优先，退回可执行目录）。 */
        static std::string ResolveIniPath();

        bool m_Initialized = false;
        bool m_Visible = true;
        float m_Scale = 1.0f;

        // 主题状态
        EditorThemeId m_Theme = EditorThemeId::Dark;

        // 字体状态
        std::string m_FontPath;
        float m_FontSize = 16.0f;
        bool m_CjkFontAttempted = false;

        // 帧间待应用状态（-1 = 无待处理）
        float m_PendingScale = -1.0f;
        int   m_PendingTheme = -1;

        std::string m_IniPath;
    };

} // namespace Engine

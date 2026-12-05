#pragma once

/**
 * @file MenuManager.h
 * @brief 游戏内置菜单管理器 — 管理运行时菜单的页面切换与状态
 *
 * 设计原则：
 *   - 全局单对象，所有菜单状态作为显式成员
 *   - 页式切换（MainMenu / Settings / Pause / GameUI）
 *   - 内置 ImGui 渲染（编辑器模式），预留运行时自定义渲染接口
 *   - 与 EngineEditor 分工：Editor = 编辑器UI，MenuManager = 运行时游戏菜单
 *   - 生命周期由宿主负责：Application 只在 Play 状态下渲染，但不会自动打开
 *     任何页面；独立游戏通过 Open()/NavigateTo() 决定标题与暂停流程
 *
 * Production note: the Nova EngineHost owns a headless Application and never
 * creates a UIManager, so this ImGui menu is only usable by standalone apps
 * that own a UI surface (currently the _3DTest sandbox). The production editor
 * exposes its runtime debug controls through the Avalonia Game Debug flyout in
 * ScenePanelView instead.
 */

#include "Engine/Types.h"
#include "Engine/Core/Input.h"
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace Engine {

    class MenuManager {
    public:
        // ============================================================
        // 菜单页枚举
        // ============================================================
        enum class Page : uint8 {
            None        = 0,     // 不在菜单中（全屏游戏）
            MainMenu    = 1,     // 主菜单（标题画面）
            Settings    = 2,     // 设置页
            Pause       = 3,     // 暂停菜单
            GameUI      = 4,     // 游戏内 HUD
            COUNT
        };

        // ============================================================
        // 语义动作（键盘、手柄、触摸都映射到这里）
        // ============================================================
        enum class Action : uint8 {
            NavigateUp = 0,
            NavigateDown,
            NavigateLeft,
            NavigateRight,
            Accept,
            Cancel,
        };

        // ============================================================
        // 菜单项定义（用于列表式菜单）
        // ============================================================
        struct MenuItem {
            std::string label;
            std::function<void()> action;
            bool enabled = true;
        };

        // ============================================================
        // 构造 / 析构
        // ============================================================
        MenuManager();
        ~MenuManager() = default;

        MenuManager(const MenuManager&) = delete;
        MenuManager& operator=(const MenuManager&) = delete;

        // ============================================================
        // 状态查询（页面切换只允许通过 NavigateTo/Open/Close/Back）
        // ============================================================

        /** 当前页面。 */
        Page GetPage() const { return currentPage; }

        /** 菜单是否可见。 */
        bool IsVisible() const { return isVisible; }

        /** 显隐开关（仅供过渡/宿主调试；正常导航请用 Open/Close）。 */
        void SetVisible(bool visible) { isVisible = visible; }

        /** 当前整体透明度。 */
        float32 GetAlpha() const { return alpha; }

        /** 设置整体透明度。 */
        void SetAlpha(float32 value) { alpha = value; }

        /** 主菜单/设置/暂停页会冻结游戏模拟；GameUI 与 None 不会。 */
        bool IsGameplayPaused() const;

        /** 是否有任何非 HUD 页面正在显示。 */
        bool IsInteractiveMenuOpen() const;

        // ============================================================
        // 生命周期 — 由 Application 调用
        // ============================================================

        /** 每帧更新动画/计时器/输入 */
        void OnUpdate(float32 dt);

        /**
         * @brief 绘制菜单（编辑器模式使用 ImGui，运行时使用自定义渲染）
         *
         * 当前实现使用 ImGui 绘制，便于快速调试。
         * 运行时可重写为自定义 OpenGL/Vulkan 渲染。
         */
        void OnImGui();

        // ============================================================
        // 页面导航
        // ============================================================

        /** 切换到指定页面 */
        void NavigateTo(Page page);

        /** 打开指定页面（自动设为可见）；Page::None 等价于 Close。 */
        void Open(Page page);

        /** 关闭菜单并清空返回栈。 */
        void Close();

        /** 确认/选中当前项 */
        void Confirm();

        /** 返回上一页 */
        void Back();

        /** 获取当前页面的友好名称 */
        static const char* PageName(Page page);

        // ============================================================
        // 输入处理
        // ============================================================

        /** 处理键盘输入（由 Application 或 EngineEditor 转发） */
        void OnKeyPressed(KeyCode key);

        /** 语义动作入口：手柄/触摸层不需要伪造 KeyCode。 */
        void OnAction(Action action);

        // ============================================================
        // 配置 / 本地化 / 设置
        // ============================================================

        /** 注册退出游戏回调 */
        void SetQuitCallback(std::function<void()> cb) { m_QuitCallback = std::move(cb); }

        /** 注册开始游戏回调 */
        void SetStartGameCallback(std::function<void()> cb) { m_StartGameCallback = std::move(cb); }

        using TextProvider =
            std::function<std::string(const std::string& key, const std::string& fallback)>;

        /** 可选文案提供器；未设置时使用内置英文 fallback。 */
        void SetTextProvider(TextProvider provider) { m_TextProvider = std::move(provider); }

        /** 获取菜单文案（走 provider，否则返回 fallback）。 */
        std::string Text(const std::string& key, const std::string& fallback) const;

        /** 设置持久化路径；为空时不做落盘。 */
        void SetSettingsPath(std::string path) { m_SettingsPath = std::move(path); }

        /** 从路径加载设置；文件不存在时保留默认值。 */
        bool LoadSettings();

        /** 立即保存当前设置（仅在 dirty 时写盘）。 */
        bool SaveSettings();

        /** 若设置已修改则落盘；供退出/停止 Play 时调用。 */
        void FlushSettings();

        void SetMasterVolume(float32 volume);
        void SetSfxVolume(float32 volume);
        void SetFullscreen(bool fullscreen);

        float32 GetMasterVolume() const { return m_MasterVolume; }
        float32 GetSfxVolume() const { return m_SfxVolume; }
        bool IsFullscreen() const { return m_Fullscreen; }

        /** 音频/窗口后端接入点；设置变化与加载完成时都会调用。 */
        void SetMasterVolumeChangedCallback(std::function<void(float32)> cb) {
            m_MasterVolumeChanged = std::move(cb);
            if (m_MasterVolumeChanged) m_MasterVolumeChanged(m_MasterVolume);
        }
        void SetSfxVolumeChangedCallback(std::function<void(float32)> cb) {
            m_SfxVolumeChanged = std::move(cb);
            if (m_SfxVolumeChanged) m_SfxVolumeChanged(m_SfxVolume);
        }
        void SetFullscreenChangedCallback(std::function<void(bool)> cb) {
            m_FullscreenChanged = std::move(cb);
            if (m_FullscreenChanged) m_FullscreenChanged(m_Fullscreen);
        }

    private:
        // ============================================================
        // 各页面绘制
        // ============================================================

        void DrawMainMenuPage();
        void DrawSettingsPage();
        void DrawPausePage();
        void DrawHUD();

        void DrawMenuItemList(const std::vector<MenuItem>& items, int32& selected);

        // ============================================================
        // 内部状态
        // ============================================================

        // 当前页面 / 可见性 / 透明度
        Page    currentPage = Page::None;
        bool    isVisible   = true;
        float32 alpha       = 1.0f;

        // 当前选中的菜单项索引
        int32 m_SelectedIndex = 0;

        // 返回栈：保存进入当前页之前的页面，避免依赖单一 m_PreviousPage。
        std::vector<Page> m_PageStack;

        // 设置页状态
        int32   m_SelectedSetting = 0;
        float32 m_MasterVolume    = 1.0f;
        float32 m_SfxVolume       = 1.0f;
        bool    m_Fullscreen      = false;

        // 设置持久化
        std::string m_SettingsPath;
        bool        m_SettingsDirty = false;

        // 文案提供器
        TextProvider m_TextProvider;

        // 回调
        std::function<void()> m_QuitCallback;
        std::function<void()> m_StartGameCallback;
        std::function<void(float32)> m_MasterVolumeChanged;
        std::function<void(float32)> m_SfxVolumeChanged;
        std::function<void(bool)>    m_FullscreenChanged;
    };

} // namespace Engine
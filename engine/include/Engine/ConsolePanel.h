#pragma once

/**
 * @file ConsolePanel.h
 * @brief 游戏内置控制台 — 支持日志显示 + 命令输入
 *
 * 功能：
 *   - 显示 ConsoleLog 环形缓冲区的内容（自动滚动 / 着色 / 过滤）
 *   - 底部命令输入行，支持历史记录（↑/↓）、Tab 自动补全
 *   - 与 ConsoleCommandRegistry 协作执行命令
 *   - 通过 `~` 键（或代码调用）切换可见性
 */

#include "Engine/Types.h"
#include "Engine/Editor/EditorConsoleTools.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

namespace Engine {

    class ConsolePanel {
    public:
        ConsolePanel() = default;
        ~ConsolePanel() = default;

        ConsolePanel(const ConsolePanel&) = delete;
        ConsolePanel& operator=(const ConsolePanel&) = delete;

        // ── 渲染 ──
        /** 在 OnImGui() 中调用，绘制控制台窗口（日志 + 命令输入行） */
        void OnImGui();

        // ── 显示控制 ──
        /// Target window height as a fraction of the main viewport
        /// height (clamped [0.05, 1.0]); applied at the next OnImGui.
        /// GetHeightRatio returns the last applied/measured ratio.
        void SetHeightRatio(float ratio) {
            if (!std::isfinite(ratio)) return;
            m_PendingHeightRatio = std::clamp(ratio, 0.05f, 1.0f);
            m_HeightRatio = m_PendingHeightRatio;
        }
        float GetHeightRatio() const { return m_HeightRatio; }

        void SetVisible(bool visible);
        bool IsVisible() const { return m_Visible; }
        void ToggleVisibility();

        // ── 输入控制 ──
        /** 是否正在捕获键盘输入（用于控制游戏输入阻塞） */
        bool IsCapturingInput() const { return m_Visible && m_InputActive; }

        /** 强制聚焦到输入框 */
        void FocusInput();

        /** 执行一条命令（程序化调用） */
        void ExecuteCommand(const std::string& cmd);

        /** 向控制台输出一行文本 */
        void Print(const std::string& text);

        // ── 溯源 Ping（日志对象名点击 → 宿主选择联动）──
        using PingObjectCallback =
            std::function<void(const std::string& objectName)>;
        void SetPingObjectCallback(PingObjectCallback cb) {
            m_PingObjectCallback = std::move(cb);
        }

        /** 分发一次 Ping（按钮点击经此进入，便于无界面测试）。 */
        void NotifyPingObject(const std::string& objectName) {
            if (m_PingObjectCallback)
                m_PingObjectCallback(objectName);
        }

        // ── 溯源 Open-in-IDE（日志文件:行点击 → 宿主打开编辑器）──
        using OpenInIdeCallback =
            std::function<void(const std::string& file, int line)>;
        void SetOpenInIdeCallback(OpenInIdeCallback cb) {
            m_OpenInIdeCallback = std::move(cb);
        }
        void NotifyOpenInIde(const std::string& file, int line) {
            if (m_OpenInIdeCallback)
                m_OpenInIdeCallback(file, line);
        }

        // ── 配置 ──
        void SetAutoScroll(bool autoScroll) { m_AutoScroll = autoScroll; }
        bool GetAutoScroll() const { return m_AutoScroll; }
        void ToggleAutoScroll() { m_AutoScroll = !m_AutoScroll; }

        /** 获取最大保留的命令历史条数 */
        int GetMaxHistory() const { return kMaxHistory; }

    private:
        // ── 内部方法 ──
        void DrawLogSection();
        void DrawInputLine();

        /** 执行当前输入缓冲区的内容 */
        void SubmitCommand();

        /** Tab 补全当前输入 */
        void AutoComplete();

        /** 剥离注册表输出中的 Quake 风格 ^N 色码（面板按纯文本渲染） */
        static std::string StripColorCodes(const std::string& text);

        /** 从历史中加载上一条/下一条命令 */
        void HistoryPrev();
        void HistoryNext();

        // ── 状态 ──
        // 默认可见：本面板已被登记进规范停靠布局的底部区（与 Performance
        // 同区成 Tab），且 EngineEditor::Init 把 PanelVisibility::console
        // 初始化为 true。此前默认 false 使 OnImGui 在开头早退，于是
        // View > Console 这个菜单项永远没有可见效果 —— 一个死控件。
        bool m_Visible = true;
        float m_HeightRatio = 0.5f;
        float m_PendingHeightRatio = -1.0f; // <0 = nothing pending
        bool m_AutoScroll = true;
        bool m_ScrollToBottom = false;

        // ── 日志过滤状态 ──
        bool m_ShowInfo = true;
        bool m_ShowWarning = true;
        bool m_ShowError = true;
        bool m_ShowFatal = true;
        bool m_CollapseEnabled = true;
        ConsoleChannelFilter m_ChannelFilter;

        // ── 搜索过滤 ──
        char m_FilterBuf[128] = {};

        // ── 命令输入 ──
        bool m_FocusInputPending = false; ///< 下一帧在输入框前请求焦点
        bool m_InputActive = false;     ///< 输入框是否获得焦点
        char m_InputBuf[256] = {};      ///< 当前输入文本
        int  m_HistoryPos = -1;         ///< 历史导航位置（-1 = 新输入）

        /** 命令历史记录（最新的在末尾） */
        std::vector<std::string> m_CommandHistory;
        static constexpr int kMaxHistory = 64;

        PingObjectCallback m_PingObjectCallback;
        OpenInIdeCallback  m_OpenInIdeCallback;
    };

} // namespace Engine

#include "Engine/ConsolePanel.h"
#include "Engine/ConsoleCommandRegistry.h"
#include "Engine/Core/Log.h"
#include "Engine/Editor/EditorConsoleTools.h"
#include "Engine/Editor/IconsFontAwesome6.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <ctime>
#include <cstring>
#include <regex>
#include <spdlog/spdlog.h>
#include <spdlog/sinks/base_sink.h>

namespace Engine {

    // ============================================================
    // 日志条目（带元数据）
    // ============================================================
    struct LogEntry {
        std::string text;
        std::string channel;   // e.g. "Graphics", "Physics", "Network"
        int         level = 0; // 0=Info, 1=Warning, 2=Error, 3=Fatal
        uint64      timeStamp = 0;
        uint32      repeatCount = 1;  // 折叠相同日志

        // 对象溯源
        uint64      sourceObjectId = 0;
        std::string sourceObjectName;

        // 堆栈信息
        std::string sourceFile;
        int         sourceLine = 0;

        bool operator==(const LogEntry& other) const {
            return text == other.text && channel == other.channel && level == other.level;
        }
    };

    // ============================================================
    // 全局环形日志缓冲区
    // ============================================================
    namespace {
        constexpr int kMaxLogEntries = 10000;
        std::vector<LogEntry> s_LogBuffer;
        int s_LogHead = 0;
        int s_LogCount = 0;

        void PushLog(const LogEntry& entry) {
            if (s_LogBuffer.size() < kMaxLogEntries) {
                s_LogBuffer.push_back(entry);
                s_LogHead = static_cast<int>(s_LogBuffer.size()) - 1;
                s_LogCount++;
            } else {
                s_LogHead = (s_LogHead + 1) % kMaxLogEntries;
                s_LogBuffer[s_LogHead] = entry;
                s_LogCount = kMaxLogEntries;
            }
        }

        // 获取日志（从旧到新）
        std::vector<const LogEntry*> GetLogs() {
            std::vector<const LogEntry*> result;
            if (s_LogBuffer.empty()) return result;

            int start = (s_LogCount < kMaxLogEntries) ? 0 : (s_LogHead + 1) % kMaxLogEntries;
            int count = std::min(s_LogCount, kMaxLogEntries);

            for (int i = 0; i < count; ++i) {
                int idx = (start + i) % kMaxLogEntries;
                result.push_back(&s_LogBuffer[idx]);
            }
            return result;
        }
    }

    // ============================================================
    // 挂钩到日志系统（从 spdlog 重定向到控制台）
    // ============================================================
    struct ConsoleLogSink {
        static void Write(const std::string& msg, int level, const char* channel) {
            LogEntry entry;
            entry.text = msg;
            entry.level = level;
            entry.channel = channel ? channel : "General";
            entry.timeStamp = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();

            // 折叠相同日志
            if (s_LogCount > 0) {
                auto& last = s_LogBuffer[s_LogHead];
                if (last == entry) {
                    last.repeatCount++;
                    return;
                }
            }

            PushLog(entry);
        }
    };

    // ============================================================
    // ConsolePanel 实现
    // ============================================================

    void ConsolePanel::SetVisible(bool visible) {
        m_Visible = visible;
        if (visible) {
            FocusInput();
        } else {
            m_InputActive = false;
            m_FocusInputPending = false;
        }
    }

    void ConsolePanel::ToggleVisibility() {
        SetVisible(!m_Visible);
    }

    void ConsolePanel::FocusInput() {
        m_FocusInputPending = true;
        m_InputActive = true;
    }

    void ConsolePanel::ExecuteCommand(const std::string& cmd) {
        if (cmd.empty()) return;

        std::strncpy(m_InputBuf, cmd.c_str(), sizeof(m_InputBuf) - 1);
        m_InputBuf[sizeof(m_InputBuf) - 1] = '\0';
        SubmitCommand();
    }

    void ConsolePanel::Print(const std::string& text) {
        ConsoleLogSink::Write(text, 0, "Console");
    }

    void ConsolePanel::OnImGui() {
        if (!m_Visible) {
            m_InputActive = false;
            m_FocusInputPending = false;
            return;
        }

        // ── G2: 首次调用时向引擎 Logger 注册桥接 sink（推模式，无类型冲突）──
        static bool s_BridgeRegistered = false;
        if (!s_BridgeRegistered) {
            s_BridgeRegistered = true;
            auto logger = spdlog::default_logger();
            if (logger) {
                class PanelBridgeSink final : public spdlog::sinks::base_sink<std::mutex> {
                protected:
                    void sink_it_(const spdlog::details::log_msg& msg) override {
                        int lvl = 0;
                        if (msg.level >= spdlog::level::warn) lvl = 1;
                        if (msg.level >= spdlog::level::err)  lvl = 2;
                        spdlog::memory_buf_t fmt;
                        formatter_->format(msg, fmt);
                        std::string text(fmt.data(), fmt.size());
                        // 去掉尾部换行
                        while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
                            text.pop_back();
                        const std::string_view loggerName =
                            msg.logger_name.size() == 0
                                ? std::string_view{}
                                : std::string_view(msg.logger_name.data(),
                                                   msg.logger_name.size());
                        const std::string channel =
                            ClassifyConsoleChannel(loggerName);
                        ConsoleLogSink::Write(text, lvl, channel.c_str());
                    }
                    void flush_() override {}
                };
                auto sink = std::make_shared<PanelBridgeSink>();
                sink->set_level(spdlog::level::trace);
                logger->sinks().push_back(sink);
                // Category loggers created before the Console first opened
                // copied the old sink list; attach the bridge to them too so
                // Graphics/Physics/Audio/AI/Network logs are not dropped and
                // the Channels toggles filter real entries.
                spdlog::apply_all([&](std::shared_ptr<spdlog::logger> existing) {
                    if (existing && existing != logger)
                        existing->sinks().push_back(sink);
                });
            }
        }

        if (m_PendingHeightRatio >= 0.0f) {
            // con_height: apply requested height ratio once.
            const float viewportH = ImGui::GetMainViewport()->Size.y;
            const float curW = ImGui::GetWindowSize().x;
            ImGui::SetNextWindowSize(
                ImVec2(curW > 0.0f ? curW : 640.0f, viewportH * m_PendingHeightRatio),
                ImGuiCond_Always);
            m_PendingHeightRatio = -1.0f;
        } else {
            ImGui::SetNextWindowSize(ImVec2(640, 300), ImGuiCond_FirstUseEver);
        }
        ImGui::SetNextWindowSizeConstraints(ImVec2(320, 150), ImVec2(FLT_MAX, FLT_MAX));
        // p_open 指向面板自己的 m_Visible。菜单项写的是 PanelVisibility::console，
        // 两者是两个 bool —— 因此 EngineEditor 每帧做**双向**同步
        // （菜单 → 面板，绘制后回读面板 → 菜单），关闭按钮与菜单项才恒等。
        // 单向同步会让关闭按钮按了又弹回，单留 p_open 则菜单项失效。
        ImGui::Begin("Console", &m_Visible);
        {
            // Reflect manual resizes in the reported ratio.
            const float viewportH = ImGui::GetMainViewport()->Size.y;
            if (viewportH > 0.0f)
                m_HeightRatio = ImGui::GetWindowSize().y / viewportH;
        }

        // ── 工具栏 ──
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4, 2));

        // 严重性过滤
        ImGui::Checkbox("Info", &m_ShowInfo); ImGui::SameLine();
        ImGui::Checkbox("Warn", &m_ShowWarning); ImGui::SameLine();
        ImGui::Checkbox("Error", &m_ShowError); ImGui::SameLine();
        ImGui::Checkbox("Fatal", &m_ShowFatal); ImGui::SameLine();

        ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical); ImGui::SameLine();

        // 频道过滤
        if (ImGui::BeginMenu("Channels")) {
            ImGui::MenuItem("Graphics", nullptr, &m_ChannelFilter.showGraphics);
            ImGui::MenuItem("Physics",  nullptr, &m_ChannelFilter.showPhysics);
            ImGui::MenuItem("Network",  nullptr, &m_ChannelFilter.showNetwork);
            ImGui::MenuItem("AI",       nullptr, &m_ChannelFilter.showAI);
            ImGui::MenuItem("Audio",    nullptr, &m_ChannelFilter.showAudio);
            ImGui::MenuItem("General",  nullptr, &m_ChannelFilter.showGeneral);
            ImGui::EndMenu();
        }
        ImGui::SameLine();

        // 自动滚动
        ImGui::Checkbox("AutoScroll", &m_AutoScroll); ImGui::SameLine();

        // 清除
        if (ImGui::Button("Clear")) {
            s_LogBuffer.clear();
            s_LogHead = -1;
            s_LogCount = 0;
        }
        ImGui::SameLine();

        // 折叠相同日志
        ImGui::Checkbox("Collapse", &m_CollapseEnabled);

        ImGui::PopStyleVar();

        // ── 搜索栏 ──
        ImGui::PushItemWidth(-1);
        ImGui::InputTextWithHint("##filter", "Search (regex supported)...",
                                 m_FilterBuf, sizeof(m_FilterBuf));
        ImGui::PopItemWidth();

        const bool filterActive = m_FilterBuf[0] != '\0';
        std::regex filterRegex;
        std::string filterError;
        bool filterValid = true;
        if (filterActive) {
            filterValid = TryCompileConsoleRegex(m_FilterBuf, filterRegex,
                                                 &filterError);
            if (!filterValid) {
                ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f),
                                   "Invalid regex filter (showing no logs): %s",
                                   filterError.c_str());
            }
        }

        ImGui::Separator();

        // ── 日志列表（虚拟滚动优化） ──
        ImGui::BeginChild("##LogRegion", ImVec2(0, -ImGui::GetFrameHeightWithSpacing() - 4),
                          ImGuiChildFlags_Borders);

        auto logs = GetLogs();
        for (const auto* entry : logs) {
            // 严重性过滤
            if ((entry->level == 0 && !m_ShowInfo) ||
                (entry->level == 1 && !m_ShowWarning) ||
                (entry->level == 2 && !m_ShowError) ||
                (entry->level == 3 && !m_ShowFatal))
                continue;

            // 频道过滤
            if (!IsConsoleChannelVisible(entry->channel, m_ChannelFilter))
                continue;

            // 搜索过滤（无效正则 Fail-Closed：不显示任何日志）
            if (filterActive) {
                if (!filterValid ||
                    !ConsoleRegexMatches(entry->text, filterRegex))
                    continue;
            }

            // 颜色
            ImVec4 color;
            switch (entry->level) {
                case 0: color = ImVec4(0.8f, 0.8f, 0.8f, 1); break;  // Info
                case 1: color = ImVec4(1.0f, 0.9f, 0.3f, 1); break;  // Warn
                case 2: color = ImVec4(1.0f, 0.3f, 0.3f, 1); break;  // Error
                case 3: color = ImVec4(1.0f, 0.1f, 0.1f, 1); break;  // Fatal
                default: color = ImVec4(0.8f, 0.8f, 0.8f, 1);
            }

            // 显示频道标签
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.4f, 0.6f, 0.8f, 1));
            ImGui::Text("[%s]", entry->channel.c_str());
            ImGui::PopStyleColor();
            ImGui::SameLine();

            // 日志文本
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            ImGui::TextUnformatted(entry->text.c_str());

            // 折叠计数
            if (m_CollapseEnabled && entry->repeatCount > 1) {
                ImGui::SameLine();
                ImGui::TextDisabled(" (x%d)", entry->repeatCount);
            }
            ImGui::PopStyleColor();

            // 对象溯源（点击可 Ping）
            if (!entry->sourceObjectName.empty()) {
                ImGui::SameLine();
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.3f, 0.7f, 0.3f, 1));
                if (ImGui::SmallButton(entry->sourceObjectName.c_str())) {
                    NotifyPingObject(entry->sourceObjectName);
                }
                ImGui::PopStyleColor();
            }

            // 堆栈跳转
            if (!entry->sourceFile.empty()) {
                ImGui::SameLine();
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.5f, 0.5f, 0.5f, 1));
                if (ImGui::SmallButton((entry->sourceFile + ":" + std::to_string(entry->sourceLine)).c_str())) {
                    NotifyOpenInIde(entry->sourceFile, entry->sourceLine);
                }
                ImGui::PopStyleColor();
            }
        }

        if (m_AutoScroll && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 20.0f) {
            ImGui::SetScrollHereY(1.0f);
        }

        ImGui::EndChild();

        // ── 命令输入行 ──
        DrawInputLine();

        ImGui::End();
    }

    void ConsolePanel::DrawInputLine() {
        ImGui::PushItemWidth(-1);
        bool reclaimFocus = false;

        if (m_FocusInputPending) {
            ImGui::SetKeyboardFocusHere();
            m_FocusInputPending = false;
        }
        const bool submitted = ImGui::InputTextWithHint(
            "##CmdInput", "Enter command...", m_InputBuf, sizeof(m_InputBuf),
            ImGuiInputTextFlags_EnterReturnsTrue |
                ImGuiInputTextFlags_CallbackCompletion |
                ImGuiInputTextFlags_CallbackHistory,
            [](ImGuiInputTextCallbackData* data) -> int {
                auto* panel = static_cast<ConsolePanel*>(data->UserData);
                if (!panel) return 0;

                if (data->EventFlag == ImGuiInputTextFlags_CallbackCompletion) {
                    panel->AutoComplete();
                } else if (data->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
                    if (data->EventKey == ImGuiKey_UpArrow)   panel->HistoryPrev();
                    if (data->EventKey == ImGuiKey_DownArrow) panel->HistoryNext();
                }
                return 0;
            },
            this);
        m_InputActive = ImGui::IsItemActive();
        if (submitted) {
            SubmitCommand();
            reclaimFocus = true;
        }
        ImGui::PopItemWidth();

        if (reclaimFocus) {
            ImGui::SetKeyboardFocusHere(-1);
            m_InputActive = true;
        }
    }

    void ConsolePanel::SubmitCommand() {
        std::string cmd(m_InputBuf);
        if (cmd.empty()) return;

        // 加入历史
        if (m_CommandHistory.empty() || m_CommandHistory.back() != cmd) {
            m_CommandHistory.push_back(cmd);
            if (static_cast<int>(m_CommandHistory.size()) > kMaxHistory) {
                m_CommandHistory.erase(m_CommandHistory.begin());
            }
        }
        m_HistoryPos = -1;

        // 显示执行的命令
        ConsoleLogSink::Write("> " + cmd, 0, "Console");

        // 面板自有命令：清屏（注册表的 clear 无法触及面板缓冲）
        if (cmd == "clear" || cmd == "cls") {
            s_LogBuffer.clear();
            s_LogHead = -1;
            s_LogCount = 0;
            m_InputBuf[0] = '\0';
            return;
        }

        // 修复（GP1-DX 审计 P1-b）：接入 ConsoleCommandRegistry ——
        // 原实现硬编码只认 clear/cls/help，完整内置命令体系悬空。
        std::string output;
        if (ConsoleCommandRegistry::Instance().Execute(cmd, output)) {
            if (!output.empty()) {
                ConsoleLogSink::Write(StripColorCodes(output), 0, "Console");
            }
        } else {
            ConsoleLogSink::Write("Unknown command: " + cmd +
                                  "  (try 'help' or 'cmdlist')", 1, "Console");
        }

        m_InputBuf[0] = '\0';
    }

    std::string ConsolePanel::StripColorCodes(const std::string& text) {
        // 注册表输出使用 Quake 风格 ^N 色码；面板按纯文本渲染，剥离之
        std::string out;
        out.reserve(text.size());
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] == '^' && i + 1 < text.size() &&
                text[i + 1] >= '0' && text[i + 1] <= '9') {
                ++i;   // 跳过色码数字
                continue;
            }
            out += text[i];
        }
        return out;
    }

    void ConsolePanel::AutoComplete() {
        // 修复（GP1-DX 审计 P1-b）：原实现依赖永不填充的候选表（DEAD）。
        // 现以当前输入为前缀查询注册表：唯一命中直接补全，多重命中列出候选。
        const std::string prefix(m_InputBuf);
        if (prefix.empty()) return;

        auto candidates = ConsoleCommandRegistry::Instance().GetCompletions(prefix);
        if (candidates.empty()) return;

        if (candidates.size() == 1) {
            std::strncpy(m_InputBuf, candidates.front().c_str(), sizeof(m_InputBuf) - 1);
            m_InputBuf[sizeof(m_InputBuf) - 1] = '\0';
            return;
        }

        std::string list = "matches:";
        for (const auto& c : candidates) list += "  " + c;
        ConsoleLogSink::Write(list, 0, "Console");
    }

    void ConsolePanel::HistoryPrev() {
        if (m_CommandHistory.empty()) return;
        if (m_HistoryPos == -1) {
            m_HistoryPos = static_cast<int>(m_CommandHistory.size()) - 1;
        } else if (m_HistoryPos > 0) {
            m_HistoryPos--;
        }
        std::strncpy(m_InputBuf, m_CommandHistory[m_HistoryPos].c_str(), sizeof(m_InputBuf) - 1);
    }

    void ConsolePanel::HistoryNext() {
        if (m_CommandHistory.empty() || m_HistoryPos < 0) return;
        m_HistoryPos++;
        if (m_HistoryPos >= static_cast<int>(m_CommandHistory.size())) {
            m_HistoryPos = -1;
            m_InputBuf[0] = '\0';
        } else {
            std::strncpy(m_InputBuf, m_CommandHistory[m_HistoryPos].c_str(), sizeof(m_InputBuf) - 1);
        }
    }

} // namespace Engine

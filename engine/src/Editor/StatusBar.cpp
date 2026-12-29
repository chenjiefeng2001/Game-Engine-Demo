#include "Engine/Editor/StatusBar.h"
#include "Engine/Editor/IconsFontAwesome6.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <utility>

namespace Engine {

    void StatusBar::OnImGui() {
        UpdateNotifications(ImGui::GetIO().DeltaTime);
        if (!m_Visible) return;

        ImGuiViewport* viewport = ImGui::GetMainViewport();
        std::function<void()> cancelAction;

        // 【核心修复】使用 ImGui 原生的 SideBar API，永远固定在底部
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 4));
        ImGui::PushStyleColor(ImGuiCol_MenuBarBg, ImVec4(0.12f, 0.12f, 0.12f, 1.0f));

        if (ImGui::BeginViewportSideBar("##MainStatusBar", viewport, ImGuiDir_Down, m_Height,
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar))
        {
            if (ImGui::BeginMenuBar()) {
                // ── 1. FPS / 帧耗时（颜色编码） ──
                ImVec4 fpsColor;
                if (m_FrameTimeMs < 16.0f)       fpsColor = ImVec4(0.2f, 0.9f, 0.3f, 1);
                else if (m_FrameTimeMs < 33.0f)  fpsColor = ImVec4(0.9f, 0.8f, 0.2f, 1);
                else                             fpsColor = ImVec4(0.9f, 0.2f, 0.2f, 1);

                // ── 靠左：帧性能 ──
                ImGui::TextColored(fpsColor, "%.0f FPS (%.1f ms)", m_FPS, m_FrameTimeMs);
                ImGui::SameLine();
                ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical); 
                ImGui::SameLine();

                ImGui::TextColored(ImVec4(0.6f, 0.8f, 1.0f, 1), "DC: %u | Tris: %uK", m_DrawCalls, m_Triangles / 1000);
                ImGui::SameLine();
                ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
                ImGui::SameLine();

                // ── 内存 / VRAM ──
                const std::string memLabel =
                    FormatStatusBarMemoryLabel(m_UsedMemMB, m_TotalMemMB);
                ImGui::TextUnformatted(memLabel.c_str());
                ImGui::SameLine();
                ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
                ImGui::SameLine();

                // ── 后台任务 ──
                {
                    std::vector<BackgroundTask> tasks;
                    {
                        std::lock_guard<std::mutex> lock(m_TaskMutex);
                        tasks = m_ActiveTasks;
                    }
                    for (size_t i = 0; i < tasks.size(); ++i) {
                        const BackgroundTask& task = tasks[i];
                        if (task.name.empty() && task.description.empty()) continue;
                        ImGui::PushID(static_cast<int>(i));
                        const std::string label =
                            task.description.empty() ? task.name : task.description;
                        if (task.isIndeterminate) {
                            ImGui::TextUnformatted(label.c_str());
                            ImGui::SameLine();
                            ImGui::TextUnformatted("...");
                        } else {
                            ImGui::TextUnformatted(label.c_str());
                            ImGui::SameLine();
                            ImGui::ProgressBar(
                                ClampEditorStatusBarProgress(task.progress),
                                ImVec2(60, 0), "");
                        }
                        if (task.cancellable && task.onCancel) {
                            ImGui::SameLine();
                            if (ImGui::SmallButton("Cancel"))
                                cancelAction = task.onCancel;
                        }
                        ImGui::PopID();
                        ImGui::SameLine();
                    }
                }

                // ── 右对齐：系统状态 ──
                // P1-c/OBS-P2（GP1-DX 审计 §7）：原按硬编码 ~300px 预留，
                // 长分支名会左侵任务区 —— 改为按实际文本逐段测量。
                const bool hasGit = !m_GitBranch.empty();
                const bool hasPlatform = !m_TargetPlatform.empty();
                const bool hasVersion = !m_EditorVersion.empty();
                const bool hasEnv = hasPlatform || hasVersion;
                std::string envText;
                if (hasPlatform && hasVersion) {
                    envText = m_TargetPlatform + " | " + m_EditorVersion;
                } else if (hasPlatform) {
                    envText = m_TargetPlatform;
                } else if (hasVersion) {
                    envText = m_EditorVersion;
                }
                {
                    const ImGuiStyle& st = ImGui::GetStyle();
                    float rightWidth = 0.0f;
                    if (hasGit) {
                        const std::string gitLine =
                            std::string(ICON_FA_CODE " ") + m_GitBranch;
                        rightWidth += ImGui::CalcTextSize(gitLine.c_str()).x;
                    }
                    if (hasEnv) {
                        const std::string platLine =
                            std::string(ICON_FA_TERMINAL " ") + envText;
                        rightWidth += ImGui::CalcTextSize(platLine.c_str()).x;
                    }
                    for (auto& toggle : m_QuickToggles)
                        rightWidth += ImGui::CalcTextSize(toggle.name.c_str()).x
                                    + st.FramePadding.x * 2.0f;   // 按钮宽
                    const float envSegments =
                        (hasGit ? 1.0f : 0.0f) + (hasEnv ? 1.0f : 0.0f);
                    rightWidth += st.ItemSpacing.x *
                                      (envSegments +
                                       static_cast<float>(m_QuickToggles.size()))
                                + st.FramePadding.x * 4.0f;       // 竖分隔线 + 余量
                    const float rightOffset = ImGui::GetWindowWidth() - rightWidth;
                    if (ImGui::GetCursorPosX() < rightOffset)
                        ImGui::SameLine(rightOffset);
                }

                // Git 分支（使用可用图标：ICON_FA_CODE）
                if (hasGit) {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1),
                                       ICON_FA_CODE " %s", m_GitBranch.c_str());
                    ImGui::SameLine();
                    ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
                    ImGui::SameLine();
                }

                // 平台版本（使用可用图标：ICON_FA_TERMINAL）
                if (hasEnv) {
                    ImGui::TextDisabled(ICON_FA_TERMINAL " %s", envText.c_str());
                    ImGui::SameLine();
                    ImGui::SeparatorEx(ImGuiSeparatorFlags_Vertical);
                    ImGui::SameLine();
                }

                // 快捷开关
                for (auto& toggle : m_QuickToggles) {
                    if (!toggle.value) continue;
                    bool val = *toggle.value;
                    if (val) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.3f, 0.6f, 0.9f, 1.0f));
                    if (ImGui::Button(toggle.name.c_str(), ImVec2(0, 0))) {
                        *toggle.value = !val;
                    }
                    if (val) ImGui::PopStyleColor();
                    if (!toggle.tooltip.empty() && ImGui::IsItemHovered())
                        ImGui::SetTooltip("%s", toggle.tooltip.c_str());
                    ImGui::SameLine();
                }

                ImGui::EndMenuBar();
            }
            ImGui::End();
        }
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();

        if (cancelAction) cancelAction();
        DrawNotifications();
    }

    void StatusBar::PushTask(const BackgroundTask& task) {
        if (!task.IsValid()) return;
        BackgroundTask normalized = task;
        normalized.progress = ClampEditorStatusBarProgress(task.progress);
        if (normalized.description.empty())
            normalized.description = normalized.name;
        std::lock_guard<std::mutex> lock(m_TaskMutex);
        for (auto& existing : m_ActiveTasks) {
            if (existing.name == normalized.name) {
                existing = std::move(normalized);
                return;
            }
        }
        m_ActiveTasks.push_back(std::move(normalized));
    }

    void StatusBar::UpdateTask(const std::string& name, float progress) {
        if (name.empty()) return;
        const float clamped = ClampEditorStatusBarProgress(progress);
        std::lock_guard<std::mutex> lock(m_TaskMutex);
        for (auto& task : m_ActiveTasks) {
            if (task.name == name) {
                task.progress = clamped;
                break;
            }
        }
    }

    void StatusBar::PopTask(const std::string& name) {
        if (name.empty()) return;
        std::lock_guard<std::mutex> lock(m_TaskMutex);
        m_ActiveTasks.erase(
            std::remove_if(m_ActiveTasks.begin(), m_ActiveTasks.end(),
                [&](const BackgroundTask& t) { return t.name == name; }),
            m_ActiveTasks.end());
    }

    bool StatusBar::HasActiveTasks() const {
        std::lock_guard<std::mutex> lock(m_TaskMutex);
        return !m_ActiveTasks.empty();
    }

    void StatusBar::ShowNotification(const std::string& message, float duration) {
        PushEditorStatusBarNotification(m_Notifications, message, duration);
    }

    void StatusBar::UpdateNotifications(float dt) {
        UpdateEditorStatusBarNotifications(m_Notifications, dt);
    }

    void StatusBar::DrawNotifications() {
        if (m_Notifications.empty()) return;

        ImGuiViewport* viewport = ImGui::GetMainViewport();
        const ImVec2 pivot(
            viewport->WorkPos.x + viewport->WorkSize.x - 12.0f,
            viewport->WorkPos.y + viewport->WorkSize.y -
                (m_Visible ? m_Height : 0.0f) - 12.0f);
        ImGui::SetNextWindowPos(pivot, ImGuiCond_Always, ImVec2(1.0f, 1.0f));
        ImGui::SetNextWindowBgAlpha(0.88f);
        const ImGuiWindowFlags flags =
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
            ImGuiWindowFlags_AlwaysAutoResize |
            ImGuiWindowFlags_NoSavedSettings |
            ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
        if (ImGui::Begin("##StatusNotifications", nullptr, flags)) {
            for (size_t i = 0; i < m_Notifications.size(); ++i) {
                const StatusBarNotification& note = m_Notifications[i];
                const float remaining =
                    note.duration > 0.0f
                        ? ClampEditorStatusBarProgress(
                              1.0f - note.timer / note.duration)
                        : 0.0f;
                ImGui::PushID(static_cast<int>(i));
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 340.0f);
                ImGui::TextUnformatted(note.message.c_str());
                ImGui::PopTextWrapPos();
                ImGui::ProgressBar(remaining, ImVec2(340.0f, 3.0f), "");
                if (i + 1 < m_Notifications.size()) ImGui::Separator();
                ImGui::PopID();
            }
        }
        ImGui::End();
    }

} // namespace Engine
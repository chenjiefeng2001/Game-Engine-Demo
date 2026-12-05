#include "Engine/Core/MenuManager.h"
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>

namespace Engine {

    namespace {
        constexpr float32 kVolumeStep = 0.05f;
        constexpr const char* kSettingsVersionKey = "version";
        constexpr uint32 kSettingsVersion = 1;

        float32 ClampVolume(float32 value) {
            return std::clamp(value, 0.0f, 1.0f);
        }
    } // namespace

    MenuManager::MenuManager() = default;

    std::string MenuManager::Text(const std::string& key,
                                  const std::string& fallback) const {
        return m_TextProvider ? m_TextProvider(key, fallback) : fallback;
    }

    bool MenuManager::IsGameplayPaused() const {
        if (!isVisible) return false;
        switch (currentPage) {
            case Page::MainMenu:
            case Page::Settings:
            case Page::Pause:
                return true;
            default:
                return false;
        }
    }

    bool MenuManager::IsInteractiveMenuOpen() const {
        return isVisible && IsGameplayPaused();
    }

    void MenuManager::OnAction(Action action) {
        switch (action) {
            case Action::NavigateUp:    OnKeyPressed(KeyCode::Up);     break;
            case Action::NavigateDown:  OnKeyPressed(KeyCode::Down);   break;
            case Action::NavigateLeft:  OnKeyPressed(KeyCode::Left);   break;
            case Action::NavigateRight: OnKeyPressed(KeyCode::Right);  break;
            case Action::Accept:        OnKeyPressed(KeyCode::Enter);  break;
            case Action::Cancel:        OnKeyPressed(KeyCode::Escape); break;
        }
    }

    void MenuManager::SetMasterVolume(float32 volume) {
        const float32 next = ClampVolume(volume);
        if (next == m_MasterVolume) return;
        m_MasterVolume = next;
        m_SettingsDirty = true;
        if (m_MasterVolumeChanged) m_MasterVolumeChanged(m_MasterVolume);
    }

    void MenuManager::SetSfxVolume(float32 volume) {
        const float32 next = ClampVolume(volume);
        if (next == m_SfxVolume) return;
        m_SfxVolume = next;
        m_SettingsDirty = true;
        if (m_SfxVolumeChanged) m_SfxVolumeChanged(m_SfxVolume);
    }

    void MenuManager::SetFullscreen(bool fullscreen) {
        if (fullscreen == m_Fullscreen) return;
        m_Fullscreen = fullscreen;
        m_SettingsDirty = true;
        if (m_FullscreenChanged) m_FullscreenChanged(m_Fullscreen);
    }

    bool MenuManager::LoadSettings() {
        if (m_SettingsPath.empty()) return false;

        std::ifstream file(m_SettingsPath);
        if (!file.is_open()) {
            m_SettingsDirty = false;
            return false;
        }

        try {
            nlohmann::json data;
            file >> data;
            if (!data.is_object()) return false;

            const float32 master = data.value("masterVolume", m_MasterVolume);
            const float32 sfx = data.value("sfxVolume", m_SfxVolume);
            const bool fullscreen = data.value("fullscreen", m_Fullscreen);

            m_MasterVolume = std::isfinite(master) ? ClampVolume(master) : 1.0f;
            m_SfxVolume = std::isfinite(sfx) ? ClampVolume(sfx) : 1.0f;
            m_Fullscreen = fullscreen;
            m_SettingsDirty = false;

            if (m_MasterVolumeChanged) m_MasterVolumeChanged(m_MasterVolume);
            if (m_SfxVolumeChanged) m_SfxVolumeChanged(m_SfxVolume);
            if (m_FullscreenChanged) m_FullscreenChanged(m_Fullscreen);
            return true;
        } catch (const nlohmann::json::exception&) {
            return false;
        }
    }

    bool MenuManager::SaveSettings() {
        if (m_SettingsPath.empty()) return false;
        if (!m_SettingsDirty) return true;

        try {
            const std::filesystem::path path(m_SettingsPath);
            const std::filesystem::path parent = path.parent_path();
            if (!parent.empty()) {
                std::filesystem::create_directories(parent);
            }

            nlohmann::json data{
                {kSettingsVersionKey, kSettingsVersion},
                {"masterVolume", m_MasterVolume},
                {"sfxVolume", m_SfxVolume},
                {"fullscreen", m_Fullscreen},
            };

            std::ofstream file(m_SettingsPath);
            if (!file.is_open()) return false;
            file << data.dump(4);
            if (!file.good()) return false;

            m_SettingsDirty = false;
            return true;
        } catch (const std::filesystem::filesystem_error&) {
            return false;
        } catch (const nlohmann::json::exception&) {
            return false;
        }
    }

    void MenuManager::FlushSettings() {
        SaveSettings();
    }

    void MenuManager::OnUpdate(float32 dt) {
        (void)dt;
        // 未来：动画过渡、计时器、自动关闭等
    }

    void MenuManager::OnImGui() {
        if (!isVisible || currentPage == Page::None) return;

        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);

        switch (currentPage) {
            case Page::MainMenu: DrawMainMenuPage(); break;
            case Page::Settings: DrawSettingsPage();  break;
            case Page::Pause:    DrawPausePage();     break;
            case Page::GameUI:   DrawHUD();           break;
            default: break;
        }

        ImGui::PopStyleVar();
    }

    // ── 导航 ──

    void MenuManager::NavigateTo(Page page) {
        if (page == currentPage) return;
        if (page == Page::None) {
            m_PageStack.clear();
        } else if (currentPage != Page::None &&
                   !(currentPage == Page::Pause && page == Page::GameUI) &&
                   (m_PageStack.empty() || m_PageStack.back() != currentPage)) {
            // 暂停 -> 恢复不算前进；同一页面连续跳转不重复压栈。
            m_PageStack.push_back(currentPage);
        }
        currentPage = page;
        m_SelectedIndex = 0;
        m_SelectedSetting = 0;
    }

    void MenuManager::Open(Page page) {
        if (page == Page::None) {
            Close();
            return;
        }
        isVisible = true;
        NavigateTo(page);
    }

    void MenuManager::Close() {
        isVisible = false;
        NavigateTo(Page::None);
    }

    void MenuManager::Confirm() {
        // 让 Enter/Accept 走与键盘完全相同的激活路径，避免两套逻辑。
        OnKeyPressed(KeyCode::Enter);
    }

    void MenuManager::Back() {
        switch (currentPage) {
            case Page::Settings:
                FlushSettings();
                [[fallthrough]];
            case Page::Pause: {
                Page target = (currentPage == Page::Pause) ? Page::GameUI : Page::MainMenu;
                if (!m_PageStack.empty()) {
                    target = m_PageStack.back();
                    m_PageStack.pop_back();
                    if (target == Page::None)
                        target = Page::GameUI;
                }
                currentPage = target;
                m_SelectedIndex = 0;
                m_SelectedSetting = 0;
                break;
            }
            case Page::MainMenu:
                // 主菜单按返回 = 退出确认（当前保留为无操作）
                break;
            default:
                break;
        }
    }

    const char* MenuManager::PageName(Page page) {
        switch (page) {
            case Page::None:     return "None";
            case Page::MainMenu: return "Main Menu";
            case Page::Settings: return "Settings";
            case Page::Pause:    return "Pause";
            case Page::GameUI:   return "Game UI";
            default:             return "Unknown";
        }
    }

    // ── 输入处理 ──

    void MenuManager::OnKeyPressed(KeyCode key) {
        if (!isVisible) return;

        switch (currentPage) {
            case Page::MainMenu:
            case Page::Pause: {
                const bool isMain = (currentPage == Page::MainMenu);
                const auto quit = [this]() {
                    FlushSettings();
                    if (m_QuitCallback) m_QuitCallback();
                };

                std::vector<MenuItem> items;
                if (isMain) {
                    items = {
                        {Text("menu.new-game", "New Game"), m_StartGameCallback},
                        {Text("menu.settings", "Settings"),
                         [this] { NavigateTo(Page::Settings); }},
                        {Text("menu.quit", "Quit"), quit},
                    };
                } else {
                    items = {
                        {Text("menu.resume", "Resume"),
                         [this] { NavigateTo(Page::GameUI); }},
                        {Text("menu.settings", "Settings"),
                         [this] { NavigateTo(Page::Settings); }},
                        {Text("menu.quit", "Quit"), quit},
                    };
                }

                const int32 count = static_cast<int32>(items.size());
                const auto move = [&](int32 direction) {
                    if (count <= 0) return;
                    for (int32 step = 1; step <= count; ++step) {
                        const int32 next =
                            (m_SelectedIndex + direction * step + count * 2) % count;
                        if (items[static_cast<size_t>(next)].enabled) {
                            m_SelectedIndex = next;
                            return;
                        }
                    }
                };

                if (key == KeyCode::Up || key == KeyCode::W) {
                    move(-1);
                } else if (key == KeyCode::Down || key == KeyCode::S) {
                    move(1);
                } else if (key == KeyCode::Enter || key == KeyCode::Space) {
                    if (m_SelectedIndex >= 0 && m_SelectedIndex < count &&
                        items[static_cast<size_t>(m_SelectedIndex)].enabled &&
                        items[static_cast<size_t>(m_SelectedIndex)].action) {
                        items[static_cast<size_t>(m_SelectedIndex)].action();
                    }
                } else if (key == KeyCode::Escape) {
                    if (!isMain) Back();
                }
                break;
            }
            case Page::Settings: {
                if (key == KeyCode::Up || key == KeyCode::W) {
                    m_SelectedSetting = (m_SelectedSetting - 1 + 3) % 3;
                } else if (key == KeyCode::Down || key == KeyCode::S) {
                    m_SelectedSetting = (m_SelectedSetting + 1) % 3;
                } else if (key == KeyCode::Left) {
                    if (m_SelectedSetting == 0) SetMasterVolume(m_MasterVolume - kVolumeStep);
                    if (m_SelectedSetting == 1) SetSfxVolume(m_SfxVolume - kVolumeStep);
                    if (m_SelectedSetting == 2) SetFullscreen(!m_Fullscreen);
                } else if (key == KeyCode::Right) {
                    if (m_SelectedSetting == 0) SetMasterVolume(m_MasterVolume + kVolumeStep);
                    if (m_SelectedSetting == 1) SetSfxVolume(m_SfxVolume + kVolumeStep);
                    if (m_SelectedSetting == 2) SetFullscreen(!m_Fullscreen);
                } else if (key == KeyCode::Escape) {
                    Back();
                }
                break;
            }
            case Page::GameUI: {
                if (key == KeyCode::Escape) NavigateTo(Page::Pause);
                break;
            }
            default:
                break;
        }
    }

    // ── 各页面绘制 ──

    void MenuManager::DrawMainMenuPage() {
        ImGuiIO& io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.4f),
                                ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 20.0f, 0));
        ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove;

        ImGui::Begin("MainMenu", nullptr, flags);

        const std::string title = Text("menu.title", "Nova");
        ImGui::TextColored(ImVec4(1, 1, 0.5f, 1), "  %s", title.c_str());
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, 10));

        std::vector<MenuItem> items = {
            {Text("menu.new-game", "New Game"), m_StartGameCallback},
            {Text("menu.settings", "Settings"),
             [this] { NavigateTo(Page::Settings); }},
            {Text("menu.quit", "Quit"),
             [this] {
                 FlushSettings();
                 if (m_QuitCallback) m_QuitCallback();
             }},
        };
        DrawMenuItemList(items, m_SelectedIndex);

        ImGui::End();
    }

    void MenuManager::DrawPausePage() {
        ImGuiIO& io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.4f),
                                ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 17.0f, 0));
        ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove;

        ImGui::Begin("Pause", nullptr, flags);

        std::vector<MenuItem> items = {
            {Text("menu.resume", "Resume"),
             [this] { NavigateTo(Page::GameUI); }},
            {Text("menu.settings", "Settings"),
             [this] { NavigateTo(Page::Settings); }},
            {Text("menu.quit", "Quit"),
             [this] {
                 FlushSettings();
                 if (m_QuitCallback) m_QuitCallback();
             }},
        };
        DrawMenuItemList(items, m_SelectedIndex);

        ImGui::End();
    }

    void MenuManager::DrawSettingsPage() {
        ImGuiIO& io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.4f),
                                ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(ImGui::GetFontSize() * 23.0f, 0));
        ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove;

        ImGui::Begin("Settings", nullptr, flags);
        const std::string title = Text("menu.settings", "Settings");
        ImGui::TextColored(ImVec4(1, 1, 0.5f, 1), "  %s", title.c_str());
        ImGui::Separator();
        const std::string note = Text(
            "menu.settings.note",
            "Changes are saved; audio/window effects require the host backend.");
        ImGui::TextWrapped("%s", note.c_str());
        ImGui::Dummy(ImVec2(0, 8));

        for (int i = 0; i < 3; ++i) {
            const bool selected = (i == m_SelectedSetting);
            ImGui::Text("%s", selected ? ">" : " ");
            ImGui::SameLine();

            if (i == 0) {
                const std::string label = Text("menu.master-volume", "Master Volume");
                ImGui::Text("%s: %.0f%%", label.c_str(), m_MasterVolume * 100.0f);
                ImGui::SameLine();
                if (ImGui::SmallButton("-##master")) {
                    m_SelectedSetting = i;
                    SetMasterVolume(m_MasterVolume - kVolumeStep);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("+##master")) {
                    m_SelectedSetting = i;
                    SetMasterVolume(m_MasterVolume + kVolumeStep);
                }
            } else if (i == 1) {
                const std::string label = Text("menu.sfx-volume", "SFX Volume");
                ImGui::Text("%s:    %.0f%%", label.c_str(), m_SfxVolume * 100.0f);
                ImGui::SameLine();
                if (ImGui::SmallButton("-##sfx")) {
                    m_SelectedSetting = i;
                    SetSfxVolume(m_SfxVolume - kVolumeStep);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("+##sfx")) {
                    m_SelectedSetting = i;
                    SetSfxVolume(m_SfxVolume + kVolumeStep);
                }
            } else {
                const std::string label = Text("menu.fullscreen", "Fullscreen");
                ImGui::Text("%s: %s", label.c_str(), m_Fullscreen ? "ON" : "OFF");
                ImGui::SameLine();
                if (ImGui::SmallButton(Text("menu.toggle", "Toggle").c_str())) {
                    m_SelectedSetting = i;
                    SetFullscreen(!m_Fullscreen);
                }
            }
        }

        ImGui::Dummy(ImVec2(0, 10));
        ImGui::Separator();
        const std::string back = Text("menu.back", "Back");
        if (ImGui::Button(("  " + back + "  ").c_str())) Back();

        ImGui::End();
    }

    void MenuManager::DrawHUD() {
        ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_Always);
        ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoInputs;
        ImGui::Begin("HUD", nullptr, flags);
        const std::string hint = Text("menu.hud.pause-hint", "ESC: Pause");
        ImGui::TextColored(ImVec4(1, 1, 1, 1), "%s", hint.c_str());
        ImGui::End();
    }

    void MenuManager::DrawMenuItemList(const std::vector<MenuItem>& items, int32& selected) {
        for (size_t i = 0; i < items.size(); ++i) {
            ImVec4 color = items[i].enabled
                ? (i == (size_t)selected ? ImVec4(1, 1, 0, 1) : ImVec4(1, 1, 1, 1))
                : ImVec4(0.5f, 0.5f, 0.5f, 1);

            char buf[128];
            std::snprintf(buf, sizeof(buf), "%s  %s",
                         (i == (size_t)selected ? ">" : " "), items[i].label.c_str());
            ImGui::TextColored(color, "%s", buf);

            // 鼠标悬停同步键盘焦点；单击即激活，保持与键盘相同的视觉选中。
            if (items[i].enabled && ImGui::IsItemHovered())
                selected = static_cast<int32>(i);

            if (ImGui::IsItemClicked() && items[i].enabled && items[i].action) {
                selected = static_cast<int32>(i);
                items[i].action();
            }
        }
    }

} // namespace Engine

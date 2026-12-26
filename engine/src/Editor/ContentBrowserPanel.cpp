#include "Engine/Editor/ContentBrowserPanel.h"
#include "Engine/Editor/EditorContentBrowserTools.h"
#include "Engine/Editor/AssetBrowserPanel.h"
#include "Engine/Editor/EditorAssetBrowserTools.h"
#include "Engine/Editor/IconsFontAwesome6.h"
#include "Engine/Core/Resources/ResourceManager.h"
#include "Engine/Core/Log.h"
#include <imgui.h>
#include <algorithm>
#include <chrono>
#include <filesystem>

namespace Engine {

    void ContentBrowserPanel::ScanAssets() {
        m_TextureFiles = ScanEditorResourceDirectory(
            EditorResourceCategoryDirectory(EditorResourceCategory::Texture),
            EditorResourceCategory::Texture);
        m_ShaderFiles = ScanEditorResourceDirectory(
            EditorResourceCategoryDirectory(EditorResourceCategory::Shader),
            EditorResourceCategory::Shader);
        m_AudioFiles = ScanEditorResourceDirectory(
            EditorResourceCategoryDirectory(EditorResourceCategory::Audio),
            EditorResourceCategory::Audio);
        m_ModelFiles = ScanEditorResourceDirectory(
            EditorResourceCategoryDirectory(EditorResourceCategory::Model),
            EditorResourceCategory::Model);
        m_MaterialFiles = ScanEditorResourceDirectory(
            EditorResourceCategoryDirectory(EditorResourceCategory::Material),
            EditorResourceCategory::Material);
        m_ScanAttempted = true;
        ENGINE_LOG_INFO("ContentBrowser",
                        "Scanned {} textures, {} shaders, {} audio, {} models, {} materials",
                        m_TextureFiles.size(), m_ShaderFiles.size(),
                        m_AudioFiles.size(), m_ModelFiles.size(),
                        m_MaterialFiles.size());
    }

    void ContentBrowserPanel::DrawSelectedInfo() const {
        if (m_SelectedPath.empty()) return;
        ImGui::Separator();
        ImGui::Text("Selected: %s", m_SelectedPath.c_str());
        const EditorResourceCategory category =
            ClassifyEditorResourcePath(m_SelectedPath);
        std::error_code ec;
        const auto size = std::filesystem::file_size(m_SelectedPath, ec);
        const std::string sizeText =
            ec ? std::string("-")
               : FormatAssetBrowserSize(static_cast<int64_t>(size));
        const std::string modified =
            FormatAssetBrowserTime(
                ec ? 0
                   : static_cast<int64_t>(std::chrono::duration_cast<
                         std::chrono::seconds>(
                         std::filesystem::last_write_time(m_SelectedPath, ec)
                             .time_since_epoch())
                         .count()));
        ImGui::TextDisabled("Type: %s | Size: %s | Modified: %s",
                            EditorResourceCategoryName(category),
                            sizeText.c_str(), modified.c_str());
    }

    void ContentBrowserPanel::DrawResourceGrid(
        const std::vector<std::string>& files,
        const std::string& emptyMessage, const char* icon,
        const char* payloadTag) {
        if (files.empty()) {
            ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "%s",
                               emptyMessage.c_str());
            return;
        }
        const float panelWidth = ImGui::GetContentRegionAvail().x;
        const int columns =
            (std::max)(1, static_cast<int>(panelWidth / 120.0f));
        ImGui::Columns(columns, nullptr, false);
        for (const std::string& resourcePath : files) {
            const std::filesystem::path path(resourcePath);
            const std::string filename = path.filename().string();
            ImGui::PushID(resourcePath.c_str());
            ImGui::BeginGroup();
            const bool selected = (m_SelectedPath == resourcePath);
            if (selected)
                ImGui::PushStyleColor(ImGuiCol_Button,
                                      ImVec4(0.25f, 0.45f, 0.75f, 1.0f));
            if (ImGui::Button((std::string(icon) + "\n" + filename).c_str(),
                              ImVec2(100, 80))) {
                m_SelectedPath = resourcePath;
            }
            if (selected) ImGui::PopStyleColor();
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", resourcePath.c_str());
            if (ImGui::BeginDragDropSource()) {
                ImGui::SetDragDropPayload(payloadTag, resourcePath.c_str(),
                                          resourcePath.size() + 1);
                ImGui::Text("%s %s", icon, filename.c_str());
                ImGui::EndDragDropSource();
            }
            ImGui::TextWrapped("%s", filename.c_str());
            ImGui::EndGroup();
            ImGui::NextColumn();
            ImGui::PopID();
        }
        ImGui::Columns(1);
    }

    void ContentBrowserPanel::OnImGui() {
        if (!m_Visible) return;

        // 窗口名必须是 "Engine Resources" 而不是 "Content Browser"：
        // 本面板浏览的是**引擎级**纹理/着色器/音频/模型/材质资源（文件系统扫描），
        // 而 AssetBrowserPanel 浏览的是**工程**资产，两者都曾叫 "Content Browser"。
        ImGui::Begin("Engine Resources", &m_Visible);

        // ── 筛选栏 ──
        ImGui::Checkbox("Textures", &m_ShowTextures); ImGui::SameLine();
        ImGui::Checkbox("Shaders", &m_ShowShaders); ImGui::SameLine();
        ImGui::Checkbox("Audio", &m_ShowAudio); ImGui::SameLine();
        ImGui::Checkbox("Models", &m_ShowModels); ImGui::SameLine();
        ImGui::Checkbox("Materials", &m_ShowMaterials); ImGui::SameLine();
        if (ImGui::SmallButton("Refresh")) ScanAssets();

        ImGui::SetNextItemWidth((std::max)(120.0f, ImGui::GetContentRegionAvail().x - 8.0f));
        ImGui::InputTextWithHint("##ResourceSearch", "Search resources...",
                                 m_SearchBuffer, sizeof(m_SearchBuffer));

        if (!m_ScanAttempted) ScanAssets();

        ImGui::Separator();

        // ── 资源列表 ──
        if (ImGui::BeginTabBar("ContentTabs")) {
            auto drawTab = [&](const char* tabName, bool show,
                               const std::vector<std::string>& files,
                               const char* emptyText, const char* icon,
                               const char* payload) {
                if (!show || !ImGui::BeginTabItem(tabName)) return;
                const auto filtered =
                    FilterEditorResourcePaths(files, m_SearchBuffer);
                DrawResourceGrid(filtered, emptyText, icon, payload);
                ImGui::EndTabItem();
            };
            drawTab("Textures", m_ShowTextures, m_TextureFiles,
                    "No texture assets found in assets/textures/",
                    ICON_FA_FILM, "CONTENT_BROWSER_ITEM");
            drawTab("Shaders", m_ShowShaders, m_ShaderFiles,
                    "No shader assets found in assets/shaders/",
                    ICON_FA_LAYER_GROUP, "CONTENT_BROWSER_ITEM");
            drawTab("Audio", m_ShowAudio, m_AudioFiles,
                    "No audio assets found in assets/audio/",
                    ICON_FA_PLAY, "CONTENT_BROWSER_ITEM");
            drawTab("Models", m_ShowModels, m_ModelFiles,
                    "No model assets found in assets/models/",
                    ICON_FA_CUBE, "CONTENT_BROWSER_ITEM");
            drawTab("Materials", m_ShowMaterials, m_MaterialFiles,
                    "No material assets found in assets/materials/",
                    ICON_FA_CIRCLE, "CONTENT_BROWSER_ITEM");
            ImGui::EndTabBar();
        }

        DrawSelectedInfo();
        ImGui::End();
    }

} // namespace Engine

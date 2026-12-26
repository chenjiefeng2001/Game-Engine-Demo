#pragma once

/**
 * @file ContentBrowserPanel.h
 * @brief 内容浏览器面板 — 浏览已加载的运行时资源
 *
 * 显示所有已加载的 Texture、Shader、AudioClip、Model、Material 等资源，
 * 支持按类型筛选、搜索、点击选中、拖拽到检视器。
 */

#include "Engine/Types.h"
#include <string>
#include <vector>
#include <functional>

namespace Engine {

    class ResourceManager;

class ContentBrowserPanel {
    public:
        ContentBrowserPanel() = default;
        ~ContentBrowserPanel() = default;

        ContentBrowserPanel(const ContentBrowserPanel&) = delete;
        ContentBrowserPanel& operator=(const ContentBrowserPanel&) = delete;

        // ── 配置 ──
        void SetVisible(bool visible) { m_Visible = visible; }
        bool IsVisible() const { return m_Visible; }
        void ToggleVisibility() { m_Visible = !m_Visible; }

        // ── 渲染 ──
        /** 在 OnImGui() 中调用，绘制内容浏览器 */
        void OnImGui();

    private:
        void DrawResourceGrid(const std::vector<std::string>& files,
                              const std::string& emptyMessage,
                              const char* icon, const char* payloadTag);
        void DrawSelectedInfo() const;
        void ScanAssets();

        bool m_Visible = false;
        bool m_ShowTextures = true;
        bool m_ShowShaders  = true;
        bool m_ShowAudio    = true;
        bool m_ShowModels   = true;
        bool m_ShowMaterials = true;
        bool m_ScanAttempted = false;
        char m_SearchBuffer[128] = {};

        // 当前选中的资源路径
        std::string m_SelectedPath;

        // 扫描结果缓存
        std::vector<std::string> m_TextureFiles;
        std::vector<std::string> m_ShaderFiles;
        std::vector<std::string> m_AudioFiles;
        std::vector<std::string> m_ModelFiles;
        std::vector<std::string> m_MaterialFiles;
    };

} // namespace Engine

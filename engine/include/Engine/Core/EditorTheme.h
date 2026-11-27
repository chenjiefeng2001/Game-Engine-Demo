#pragma once

/**
 * @file EditorTheme.h
 * @brief 编辑器主题标识（UI-THEME-1 单一真源）
 *
 * 主题标识定义在此处，调色板与尺寸表在 ImGuiUIManager 内实现。
 * 任何切换主题的入口（控制台命令、启动配置、DPI 变化重刷）都必须经过
 * UIManager::SetTheme → ImGuiUIManager::ApplyThemeAndScale 这一条路径；
 * 禁止调用方直接使用 ImGui::StyleColors* 覆写全局样式。
 */

#include "Engine/Types.h"
#include <string>

namespace Engine {

    enum class EditorThemeId : uint8 {
        Dark    = 0,
        Light   = 1,
        Classic = 2,
    };

    /** 主题名 → 标识；未知名称返回 false 且不修改 out。 */
    bool ParseEditorThemeId(const std::string& name, EditorThemeId& out);

    /** 主题标识 → 规范名称（"dark" / "light" / "classic"）。 */
    const char* EditorThemeName(EditorThemeId id);

} // namespace Engine

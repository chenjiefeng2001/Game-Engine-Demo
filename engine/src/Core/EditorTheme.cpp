#include "Engine/Core/EditorTheme.h"

#include <algorithm>
#include <cctype>

namespace Engine {

    bool ParseEditorThemeId(const std::string& name, EditorThemeId& out) {
        std::string lower = name;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        if (lower == "dark")    { out = EditorThemeId::Dark;    return true; }
        if (lower == "light")   { out = EditorThemeId::Light;   return true; }
        if (lower == "classic") { out = EditorThemeId::Classic; return true; }
        return false;
    }

    const char* EditorThemeName(EditorThemeId id) {
        switch (id) {
            case EditorThemeId::Light:   return "light";
            case EditorThemeId::Classic: return "classic";
            case EditorThemeId::Dark:
            default:                     return "dark";
        }
    }

} // namespace Engine

#pragma once

/**
 * @file EditorHierarchyTools.h
 * @brief Pure outliner color-tag palette helpers for SceneHierarchyPanel
 *        (9.586).
 */

#include "Engine/Types.h"
#include <cstdint>

namespace Engine {

    constexpr uint32 kEditorHierarchyColorTagCount = 8;

    struct EditorHierarchyColor {
        uint8 r = 0;
        uint8 g = 0;
        uint8 b = 0;
        uint8 a = 0;
    };

    /// Tag 0 clears the color; 1..kEditorHierarchyColorTagCount are valid.
    inline bool IsValidEditorHierarchyColorTag(uint32 tag) {
        return tag <= kEditorHierarchyColorTagCount;
    }

    inline const char* EditorHierarchyColorTagName(uint32 tag) {
        switch (tag) {
            case 1: return "Red";
            case 2: return "Orange";
            case 3: return "Yellow";
            case 4: return "Green";
            case 5: return "Teal";
            case 6: return "Blue";
            case 7: return "Purple";
            case 8: return "Pink";
            default: return "None";
        }
    }

    inline EditorHierarchyColor EditorHierarchyColorTagColor(uint32 tag) {
        switch (tag) {
            case 1: return { 224, 79, 79, 255 };
            case 2: return { 224, 140, 58, 255 };
            case 3: return { 224, 196, 64, 255 };
            case 4: return { 80, 196, 106, 255 };
            case 5: return { 52, 184, 180, 255 };
            case 6: return { 78, 144, 224, 255 };
            case 7: return { 158, 112, 224, 255 };
            case 8: return { 224, 106, 168, 255 };
            default: return {};
        }
    }

} // namespace Engine

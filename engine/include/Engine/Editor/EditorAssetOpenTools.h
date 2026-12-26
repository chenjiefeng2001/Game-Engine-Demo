#pragma once

/**
 * @file EditorAssetOpenTools.h
 * @brief Pure asset-open routing for AssetBrowserPanel / EngineEditor (9.597).
 *
 * Asset browsing used to hand every double-clicked file to the operating
 * system (ShellExecute on Windows) and had no callback hook for internal
 * editors; AnimationEditorPanel::OpenClip/OpenStateMachine consequently had
 * zero production callers.  Routing logic lives here so the fallback rules are
 * testable without ImGui:
 *
 *   - a known AssetType is authoritative (AnimationClip -> internal editor)
 *   - Unknown entries may still route by extension (".anim", case-insensitive)
 *   - everything else falls back to the external handler (fail-closed default)
 */

#include "Engine/Editor/AssetTypes.h"

#include <cstdint>
#include <string>

namespace Engine {

enum class EditorAssetOpenRoute : uint8_t {
    External,
    AnimationClip
};

inline bool EndsWithAnimExtension(const std::string& path) {
    static constexpr const char* kSuffix = ".anim";
    constexpr size_t kLen = 5;
    if (path.size() <= kLen) return false;
    const size_t start = path.size() - kLen;
    auto lowerAscii = [](char c) -> char {
        return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    };
    for (size_t i = 0; i < kLen; ++i) {
        if (lowerAscii(path[start + i]) != kSuffix[i]) return false;
    }
    return true;
}

/// Decides whether an asset is opened by an internal editor or externally.
inline EditorAssetOpenRoute ResolveEditorAssetOpenRoute(
    AssetType type, const std::string& physicalPath) {
    if (type == AssetType::AnimationClip) {
        return EditorAssetOpenRoute::AnimationClip;
    }
    if (type == AssetType::Unknown &&
        EndsWithAnimExtension(physicalPath)) {
        return EditorAssetOpenRoute::AnimationClip;
    }
    return EditorAssetOpenRoute::External;
}

inline bool IsInternalEditorAssetOpenRoute(EditorAssetOpenRoute route) {
    return route != EditorAssetOpenRoute::External;
}

}  // namespace Engine

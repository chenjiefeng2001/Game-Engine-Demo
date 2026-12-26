#pragma once

/**
 * @file EditorSceneViewerTools.h
 * @brief Pure categorization, search and overlay projection helpers for the
 *        Scene Viewer panel (9.572).
 */

#include "Engine/Types.h"
#include "Engine/Core/RHI/MathTypes.h"
#include "Engine/Core/Level/Level.h"
#include "Engine/Editor/SceneViewerPanel.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace Engine {

    namespace SceneViewerToolsDetail {

        inline std::string Lower(std::string value) {
            for (char& ch : value)
                ch = static_cast<char>(
                    std::tolower(static_cast<unsigned char>(ch)));
            return value;
        }

        inline std::string Trim(const std::string& value) {
            size_t begin = 0;
            size_t end = value.size();
            while (begin < end &&
                   std::isspace(static_cast<unsigned char>(value[begin])))
                ++begin;
            while (end > begin &&
                   std::isspace(static_cast<unsigned char>(value[end - 1])))
                --end;
            return value.substr(begin, end - begin);
        }

    } // namespace SceneViewerToolsDetail

    inline SceneCategoryGroup MapLevelCategoryToViewerGroup(
        LevelCategory category) {
        switch (category) {
            case LevelCategory::Persistent: return SceneCategoryGroup::Persistent;
            case LevelCategory::Streaming: return SceneCategoryGroup::Environment;
            case LevelCategory::SubLevel: return SceneCategoryGroup::Environment;
            case LevelCategory::Cinematic: return SceneCategoryGroup::Cinematic;
            case LevelCategory::Debug: return SceneCategoryGroup::Debug;
            case LevelCategory::Main:
            default: return SceneCategoryGroup::Gameplay;
        }
    }

    /// Deterministic fallback when a scene is not registered as a Level.
    inline SceneCategoryGroup GuessSceneCategoryFromName(
        const std::string& sceneName) {
        const std::string lower =
            SceneViewerToolsDetail::Lower(
                SceneViewerToolsDetail::Trim(sceneName));
        if (lower.empty()) return SceneCategoryGroup::Gameplay;
        const auto contains = [&](const char* token) {
            return lower.find(token) != std::string::npos;
        };
        if (contains("debug") || contains("test"))
            return SceneCategoryGroup::Debug;
        if (contains("cinematic") || contains("cutscene") ||
            contains("movie"))
            return SceneCategoryGroup::Cinematic;
        if (lower.size() >= 2 &&
            lower.compare(lower.size() - 2, 2, "ui") == 0)
            return SceneCategoryGroup::UI;
        if (contains("ui_") || contains("_ui") || contains("menu") ||
            contains("hud"))
            return SceneCategoryGroup::UI;
        if (contains("persistent") || contains("global"))
            return SceneCategoryGroup::Persistent;
        if (contains("environment") || contains("env_") ||
            contains("stream") || contains("world") ||
            contains("forest"))
            return SceneCategoryGroup::Environment;
        return SceneCategoryGroup::Gameplay;
    }

    inline bool SceneViewerNameMatchesSearch(const std::string& displayName,
                                             const std::string& query) {
        const std::string trimmed =
            SceneViewerToolsDetail::Trim(query);
        if (trimmed.empty()) return true;
        const std::string needle = SceneViewerToolsDetail::Lower(trimmed);
        const std::string haystack =
            SceneViewerToolsDetail::Lower(displayName);
        return haystack.find(needle) != std::string::npos;
    }

    /// Projects a world point through a column-major view-projection matrix
    /// into viewport pixels (top-left origin). Points behind the camera
    /// (w <= 1e-4), non-finite inputs/matrices return false.
    inline bool ProjectSceneViewerPoint(const Mat4& viewProjection,
                                        const Vec3& world,
                                        float viewportWidth,
                                        float viewportHeight,
                                        float& outX, float& outY,
                                        float& outW) {
        if (!std::isfinite(world.x) || !std::isfinite(world.y) ||
            !std::isfinite(world.z) ||
            !std::isfinite(viewportWidth) ||
            !std::isfinite(viewportHeight) || viewportWidth <= 0.0f ||
            viewportHeight <= 0.0f)
            return false;
        for (int i = 0; i < 16; ++i) {
            if (!std::isfinite(viewProjection.data[i])) return false;
        }
        const float x = world.x;
        const float y = world.y;
        const float z = world.z;
        const float clipX = viewProjection(0, 0) * x +
                            viewProjection(0, 1) * y +
                            viewProjection(0, 2) * z +
                            viewProjection(0, 3);
        const float clipY = viewProjection(1, 0) * x +
                            viewProjection(1, 1) * y +
                            viewProjection(1, 2) * z +
                            viewProjection(1, 3);
        const float clipW = viewProjection(3, 0) * x +
                            viewProjection(3, 1) * y +
                            viewProjection(3, 2) * z +
                            viewProjection(3, 3);
        if (!std::isfinite(clipX) || !std::isfinite(clipY) ||
            !std::isfinite(clipW) || clipW <= 1e-4f)
            return false;
        const float ndcX = clipX / clipW;
        const float ndcY = clipY / clipW;
        if (!std::isfinite(ndcX) || !std::isfinite(ndcY)) return false;
        outX = (ndcX + 1.0f) * 0.5f * viewportWidth;
        outY = (1.0f - ndcY) * 0.5f * viewportHeight;
        outW = clipW;
        return true;
    }

} // namespace Engine

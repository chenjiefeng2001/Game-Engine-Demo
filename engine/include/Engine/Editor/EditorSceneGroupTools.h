#pragma once

/**
 * @file EditorSceneGroupTools.h
 * @brief Pure scene-group editing/validation/filter helpers shared by the
 *        Scene Manager panel and tests (9.567).
 */

#include "Engine/Types.h"
#include "Engine/Core/Scene/SceneTypes.h"
#include <cctype>
#include <string>
#include <vector>

namespace Engine {

    /// Editable copy of one scene group. Strings may be padded while the user
    /// types; BuildSceneGroupFromEditState trims them and validates the result.
    struct SceneGroupEditState {
        std::string groupName;
        std::string masterScene;
        std::string description;
        bool        isStreaming = false;
        float       boundingRadius = 0.0f;
        std::vector<SceneGroupEntry> entries;
    };

    struct SceneGroupValidationIssue {
        std::string groupName;
        std::string message;
    };

    namespace SceneGroupToolsDetail {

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

        inline std::string Lower(std::string value) {
            for (char& ch : value)
                ch = static_cast<char>(
                    std::tolower(static_cast<unsigned char>(ch)));
            return value;
        }

        inline bool ContainsInsensitive(const std::string& haystack,
                                        const std::string& loweredNeedle) {
            return Lower(haystack).find(loweredNeedle) != std::string::npos;
        }

    } // namespace SceneGroupToolsDetail

    /// Copies a runtime scene group into an editable state.
    inline SceneGroupEditState MakeSceneGroupEditState(const SceneGroup& group) {
        SceneGroupEditState state;
        state.groupName = group.groupName;
        state.masterScene = group.masterScene;
        state.description = group.description;
        state.isStreaming = group.isStreaming;
        state.boundingRadius = group.boundingRadius;
        state.entries = group.subScenes;
        return state;
    }

    /// Converts @p edit into a validated runtime group. Trims names and the
    /// description; fails closed (leaving @p outGroup untouched) on invalid
    /// identifiers, duplicate scenes, out-of-range priorities/radius or
    /// non-finite radius.
    inline bool BuildSceneGroupFromEditState(const SceneGroupEditState& edit,
                                             SceneGroup& outGroup,
                                             std::string* outError = nullptr) {
        SceneGroup group;
        group.groupName = SceneGroupToolsDetail::Trim(edit.groupName);
        group.masterScene = SceneGroupToolsDetail::Trim(edit.masterScene);
        group.description = SceneGroupToolsDetail::Trim(edit.description);
        group.isStreaming = edit.isStreaming;
        group.boundingRadius = edit.boundingRadius;
        group.subScenes.reserve(edit.entries.size());
        for (const SceneGroupEntry& entry : edit.entries) {
            SceneGroupEntry copy = entry;
            copy.sceneName = SceneGroupToolsDetail::Trim(entry.sceneName);
            group.subScenes.push_back(std::move(copy));
        }
        std::string error;
        if (!ValidateSceneGroup(group, &error)) {
            if (outError) *outError = error;
            return false;
        }
        outGroup = std::move(group);
        if (outError) outError->clear();
        return true;
    }

    /// Case-insensitive substring match over group name, master scene,
    /// description and sub-scene names. Empty/whitespace query matches all.
    inline bool SceneGroupMatchesSearch(const SceneGroup& group,
                                        const std::string& query) {
        const std::string trimmed =
            SceneGroupToolsDetail::Trim(query);
        if (trimmed.empty()) return true;
        const std::string needle =
            SceneGroupToolsDetail::Lower(trimmed);
        if (SceneGroupToolsDetail::ContainsInsensitive(group.groupName, needle) ||
            SceneGroupToolsDetail::ContainsInsensitive(group.masterScene, needle) ||
            SceneGroupToolsDetail::ContainsInsensitive(group.description, needle))
            return true;
        for (const SceneGroupEntry& entry : group.subScenes) {
            if (SceneGroupToolsDetail::ContainsInsensitive(entry.sceneName,
                                                           needle))
                return true;
        }
        return false;
    }

    /// Collects per-group validation errors plus duplicate group-name issues.
    inline std::vector<SceneGroupValidationIssue> CollectSceneGroupIssues(
        const std::vector<SceneGroup>& groups) {
        std::vector<SceneGroupValidationIssue> issues;
        for (size_t i = 0; i < groups.size(); ++i) {
            const std::string display =
                groups[i].groupName.empty() ? std::string("<unnamed>")
                                            : groups[i].groupName;
            std::string error;
            if (!ValidateSceneGroup(groups[i], &error))
                issues.push_back({display, error});
            for (size_t j = 0; j < i; ++j) {
                if (!groups[i].groupName.empty() &&
                    groups[j].groupName == groups[i].groupName) {
                    issues.push_back({display,
                                      "duplicate group name '" +
                                          groups[i].groupName + "'"});
                    break;
                }
            }
        }
        return issues;
    }

} // namespace Engine

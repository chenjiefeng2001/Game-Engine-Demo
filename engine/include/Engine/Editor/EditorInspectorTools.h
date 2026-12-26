#pragma once

/**
 * @file EditorInspectorTools.h
 * @brief Pure filtering, editability and multi-target helpers for the
 *        Inspector panel (9.584 / 9.592).
 */

#include "Engine/Types.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace Engine {

    class GameObject;

    /// Hard cap on the multi-selection the Inspector accepts; anything past
    /// it is truncated (the panel still edits the surviving targets).
    inline constexpr size_t kInspectorMaxMultiTargets = 256;

    namespace EditorInspectorToolsDetail {
        inline std::string LowerAscii(std::string value) {
            for (char& ch : value) {
                ch = static_cast<char>(
                    std::tolower(static_cast<unsigned char>(ch)));
            }
            return value;
        }

        inline std::vector<std::string> SplitTokens(const std::string& query) {
            std::vector<std::string> tokens;
            std::string current;
            for (char ch : query) {
                if (std::isspace(static_cast<unsigned char>(ch))) {
                    if (!current.empty()) {
                        tokens.push_back(std::move(current));
                        current.clear();
                    }
                } else {
                    current.push_back(ch);
                }
            }
            if (!current.empty()) tokens.push_back(std::move(current));
            return tokens;
        }
    } // namespace EditorInspectorToolsDetail

    /// Locking the inspector always disables editing, including Debug mode
    /// (Debug only reveals extra diagnostics).
    inline bool IsInspectorEditingAllowed(bool locked) {
        return !locked;
    }

    /// Substring token filter: the query is split on whitespace and every
    /// token must appear in @p candidate. An empty/whitespace-only query
    /// matches everything. Matching is case-insensitive unless @p matchCase.
    inline bool InspectorTextMatchesFilter(const std::string& candidate,
                                           const std::string& query,
                                           bool matchCase = false) {
        const auto tokens =
            EditorInspectorToolsDetail::SplitTokens(query);
        if (tokens.empty()) return true;
        const std::string haystack =
            matchCase ? candidate
                      : EditorInspectorToolsDetail::LowerAscii(candidate);
        for (const std::string& token : tokens) {
            const std::string needle =
                matchCase ? token
                          : EditorInspectorToolsDetail::LowerAscii(token);
            if (haystack.find(needle) == std::string::npos) return false;
        }
        return true;
    }

    /// Component visibility combines the disabled toggle and the text filter.
    inline bool IsInspectorComponentVisible(const std::string& displayName,
                                            bool enabled,
                                            const std::string& query,
                                            bool matchCase,
                                            bool showDisabled) {
        if (!showDisabled && !enabled) return false;
        return InspectorTextMatchesFilter(displayName, query, matchCase);
    }

    /// Normalises a multi-selection: null pointers and duplicates (pointer
    /// identity) are dropped, original order is preserved and the list is
    /// capped at @p limit. @p limit == 0 yields an empty list.
    inline std::vector<GameObject*> SanitizeInspectorMultiTargets(
        const std::vector<GameObject*>& targets,
        size_t limit = kInspectorMaxMultiTargets) {
        std::vector<GameObject*> sanitized;
        if (limit == 0) return sanitized;
        sanitized.reserve(std::min(targets.size(), limit));
        for (GameObject* target : targets) {
            if (!target) continue;
            if (std::find(sanitized.begin(), sanitized.end(), target) !=
                sanitized.end()) {
                continue;
            }
            sanitized.push_back(target);
            if (sanitized.size() >= limit) break;
        }
        return sanitized;
    }

    /// True when the sampled vectors are not all equal within @p epsilon,
    /// i.e. the Inspector must label the field as mixed across the
    /// multi-selection. Non-finite samples always count as mixed, and fewer
    /// than two samples are never mixed.
    inline bool IsMixedInspectorVec3(const std::vector<Vec3>& values,
                                     float epsilon = 1e-4f) {
        if (values.size() < 2) return false;
        if (!std::isfinite(epsilon) || epsilon < 0.0f) epsilon = 1e-4f;
        const Vec3& first = values.front();
        if (!std::isfinite(first.x) || !std::isfinite(first.y) ||
            !std::isfinite(first.z)) {
            return true;
        }
        for (size_t i = 1; i < values.size(); ++i) {
            const Vec3& value = values[i];
            if (!std::isfinite(value.x) || !std::isfinite(value.y) ||
                !std::isfinite(value.z)) {
                return true;
            }
            if (std::fabs(value.x - first.x) > epsilon ||
                std::fabs(value.y - first.y) > epsilon ||
                std::fabs(value.z - first.z) > epsilon) {
                return true;
            }
        }
        return false;
    }

    /// Applies the primary target's edit as an offset (after - before) to
    /// @p target. Fail-closed: a non-finite input or a non-finite result
    /// leaves @p target untouched and returns false.
    inline bool ApplyInspectorTransformDelta(const Vec3& before,
                                             const Vec3& after,
                                             Vec3& target) {
        if (!std::isfinite(before.x) || !std::isfinite(before.y) ||
            !std::isfinite(before.z) || !std::isfinite(after.x) ||
            !std::isfinite(after.y) || !std::isfinite(after.z)) {
            return false;
        }
        const Vec3 delta = after - before;
        const Vec3 next = target + delta;
        if (!std::isfinite(next.x) || !std::isfinite(next.y) ||
            !std::isfinite(next.z)) {
            return false;
        }
        target = next;
        return true;
    }

} // namespace Engine

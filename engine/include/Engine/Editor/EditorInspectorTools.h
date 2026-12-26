#pragma once

/**
 * @file EditorInspectorTools.h
 * @brief Pure filtering and editability helpers for the Inspector panel
 *        (9.584).
 */

#include "Engine/Types.h"
#include <cctype>
#include <string>
#include <utility>
#include <vector>

namespace Engine {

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

} // namespace Engine

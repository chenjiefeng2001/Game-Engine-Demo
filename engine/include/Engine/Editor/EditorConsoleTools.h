#pragma once

/**
 * @file EditorConsoleTools.h
 * @brief Pure log channel and regex filtering helpers for ConsolePanel
 *        (9.585).
 */

#include "Engine/Types.h"
#include <regex>
#include <string>
#include <utility>

namespace Engine {

    struct ConsoleChannelFilter {
        bool showGraphics = true;
        bool showPhysics = true;
        bool showNetwork = true;
        bool showAI = true;
        bool showAudio = true;
        bool showGeneral = true;
    };

    /// Built-in channels map to their dedicated toggles; all other channels
    /// ("General", "Console", "Engine", custom...) follow showGeneral so the
    /// General checkbox is never a dead control.
    inline bool IsConsoleChannelVisible(const std::string& channel,
                                        const ConsoleChannelFilter& filter) {
        if (channel == "Graphics") return filter.showGraphics;
        if (channel == "Physics") return filter.showPhysics;
        if (channel == "Network") return filter.showNetwork;
        if (channel == "AI") return filter.showAI;
        if (channel == "Audio") return filter.showAudio;
        return filter.showGeneral;
    }

    /// Compiles a case-insensitive regex into @p out. On failure @p out is
    /// left untouched and @p error (when non-null) receives the reason.
    inline bool TryCompileConsoleRegex(const std::string& pattern,
                                       std::regex& out,
                                       std::string* error = nullptr) {
        if (error) error->clear();
        try {
            std::regex compiled(pattern, std::regex::icase);
            out = std::move(compiled);
            return true;
        } catch (const std::regex_error& e) {
            if (error) *error = e.what();
            return false;
        }
    }

    inline bool ConsoleRegexMatches(const std::string& text,
                                    const std::regex& pattern) {
        try {
            return std::regex_search(text, pattern);
        } catch (...) {
            return false;
        }
    }

} // namespace Engine

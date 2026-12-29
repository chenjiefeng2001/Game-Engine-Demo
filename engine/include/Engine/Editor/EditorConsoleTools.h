#pragma once

/**
 * @file EditorConsoleTools.h
 * @brief Pure log channel and regex filtering helpers for ConsolePanel
 *        (9.585).
 */

#include "Engine/Types.h"
#include <cctype>
#include <regex>
#include <string>
#include <string_view>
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

    /// Maps a spdlog logger/category name to one of the Console channel
    /// filter buckets so the Channels menu toggles filter real entries.
    /// Unknown categories fall through to "Engine" (the General bucket).
    inline std::string ClassifyConsoleChannel(std::string_view loggerName) {
        std::string lower;
        lower.reserve(loggerName.size());
        for (char c : loggerName) {
            lower.push_back(static_cast<char>(
                std::tolower(static_cast<unsigned char>(c))));
        }
        const auto contains = [&lower](const char* token) {
            return lower.find(token) != std::string::npos;
        };
        if (contains("physics") || contains("jolt") || contains("box2d"))
            return "Physics";
        if (contains("audio") || contains("openal") || contains("sound"))
            return "Audio";
        if (contains("network") || contains("socket") ||
            lower == "net" || lower.rfind("net_", 0) == 0)
            return "Network";
        if (lower == "ai" || lower.rfind("ai_", 0) == 0 ||
            contains("agent") || contains("script") || contains("lua") ||
            contains("wasm") || contains("gameplay"))
            return "AI";
        if (contains("graphics") || contains("render") ||
            contains("opengl") || contains("shader") ||
            contains("texture") || contains("rhi") ||
            lower.rfind("gl46", 0) == 0 || contains("camera"))
            return "Graphics";
        return "Engine";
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

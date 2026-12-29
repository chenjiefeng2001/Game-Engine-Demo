#pragma once

/**
 * @file EditorStatusBarTools.h
 * @brief Pure notification and progress helpers for the editor StatusBar
 *        (9.583).
 */

#include "Engine/Types.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace Engine {

    struct StatusBarNotification {
        std::string message;
        float timer = 0.0f;
        float duration = 3.0f;
    };

    namespace EditorStatusBarToolsDetail {
        inline bool IsBlankMessage(const std::string& message) {
            for (char ch : message) {
                if (!std::isspace(static_cast<unsigned char>(ch)))
                    return false;
            }
            return true;
        }
    } // namespace EditorStatusBarToolsDetail

    inline float SanitizeStatusBarDuration(float duration) {
        if (!std::isfinite(duration) || duration <= 0.0f) return 3.0f;
        return duration;
    }

    /// Appends a notification, rejecting empty/whitespace-only messages and
    /// zero capacity. Invalid durations fall back to 3 seconds. When the queue
    /// exceeds @p maxCount the oldest entries are dropped.
    inline bool PushEditorStatusBarNotification(
        std::vector<StatusBarNotification>& notifications,
        const std::string& message, float duration = 3.0f,
        size_t maxCount = 5) {
        if (maxCount == 0 ||
            message.empty() ||
            EditorStatusBarToolsDetail::IsBlankMessage(message))
            return false;
        if (notifications.size() >= maxCount) {
            const size_t removeCount = notifications.size() - maxCount + 1;
            notifications.erase(notifications.begin(),
                                notifications.begin() +
                                    static_cast<std::ptrdiff_t>(removeCount));
        }
        StatusBarNotification notification;
        notification.message = message;
        notification.timer = 0.0f;
        notification.duration = SanitizeStatusBarDuration(duration);
        notifications.push_back(std::move(notification));
        return true;
    }

    namespace EditorStatusBarToolsDetail {
        inline void TrimStatusBarLine(std::string& line) {
            while (!line.empty() &&
                   (line.back() == '\r' || line.back() == '\n' ||
                    line.back() == ' ' || line.back() == '\t')) {
                line.pop_back();
            }
            size_t first = 0;
            while (first < line.size() &&
                   (line[first] == ' ' || line[first] == '\t')) {
                ++first;
            }
            if (first > 0) line.erase(0, first);
        }

        inline std::string ReadGitBranchFromHeadFile(
            const std::filesystem::path& head) {
            std::ifstream in(head);
            std::string line;
            if (!std::getline(in, line)) return {};
            TrimStatusBarLine(line);
            const std::string prefix = "ref: refs/heads/";
            if (line.rfind(prefix, 0) == 0 && line.size() > prefix.size())
                return line.substr(prefix.size());
            if (!line.empty())
                return line.substr(0, (std::min)(line.size(),
                                                  static_cast<size_t>(12)));
            return {};
        }
    } // namespace EditorStatusBarToolsDetail

    /// Reads the current git branch from the nearest `.git` walking up from
    /// @p start. Supports both a normal `.git/HEAD` directory and a worktree /
    /// submodule `.git` pointer file (`gitdir: <path>`). Returns empty when no
    /// repository/HEAD is available (status bar omits the branch segment).
    inline std::string DetectGitBranchFromPath(
        const std::filesystem::path& start) {
        std::error_code ec;
        std::filesystem::path dir = start;
        if (std::filesystem::is_regular_file(dir, ec)) dir = dir.parent_path();
        while (!dir.empty()) {
            const std::filesystem::path dotGit = dir / ".git";
            if (std::filesystem::is_directory(dotGit, ec) && !ec) {
                const std::filesystem::path head = dotGit / "HEAD";
                if (std::filesystem::is_regular_file(head, ec) && !ec) {
                    return EditorStatusBarToolsDetail::ReadGitBranchFromHeadFile(
                        head);
                }
            } else if (std::filesystem::is_regular_file(dotGit, ec) && !ec) {
                std::ifstream pointer(dotGit);
                std::string line;
                if (std::getline(pointer, line)) {
                    EditorStatusBarToolsDetail::TrimStatusBarLine(line);
                    const std::string prefix = "gitdir:";
                    if (line.rfind(prefix, 0) == 0) {
                        std::string target = line.substr(prefix.size());
                        EditorStatusBarToolsDetail::TrimStatusBarLine(target);
                        if (!target.empty()) {
                            std::filesystem::path gitDir(target);
                            if (gitDir.is_relative()) gitDir = dir / gitDir;
                            gitDir = gitDir.lexically_normal();
                            const std::filesystem::path head = gitDir / "HEAD";
                            if (std::filesystem::is_regular_file(head, ec) &&
                                !ec) {
                                return EditorStatusBarToolsDetail::
                                    ReadGitBranchFromHeadFile(head);
                            }
                        }
                    }
                }
            }
            const std::filesystem::path parent = dir.parent_path();
            if (parent == dir) break;
            dir = parent;
        }
        return {};
    }

    inline float ClampEditorStatusBarProgress(float progress) {
        if (!std::isfinite(progress) || progress < 0.0f) return 0.0f;
        if (progress > 1.0f) return 1.0f;
        return progress;
    }

    /// Status-bar memory label. With a real total budget show usage/percent;
    /// with total == 0 (no real budget known) show the measured amount only
    /// instead of inventing a denominator.
    inline std::string FormatStatusBarMemoryLabel(uint64 usedMB,
                                                  uint64 totalMB) {
        char buf[96];
        if (totalMB > 0) {
            const float pct = static_cast<float>(usedMB) /
                              static_cast<float>(totalMB) * 100.0f;
            std::snprintf(buf, sizeof(buf), "Mem: %llu/%llu MB (%.0f%%)",
                          static_cast<unsigned long long>(usedMB),
                          static_cast<unsigned long long>(totalMB), pct);
        } else {
            std::snprintf(buf, sizeof(buf), "VRAM: %llu MB",
                          static_cast<unsigned long long>(usedMB));
        }
        return std::string(buf);
    }

    /// Advances notification timers by @p dt and removes expired/malformed
    /// entries. Non-finite or non-positive dt leaves timers unchanged while
    /// still pruning invalid entries. Returns the number of removed entries.
    inline size_t UpdateEditorStatusBarNotifications(
        std::vector<StatusBarNotification>& notifications, float dt) {
        const bool advance = std::isfinite(dt) && dt > 0.0f;
        size_t removed = 0;
        for (auto it = notifications.begin(); it != notifications.end();) {
            const bool malformed =
                it->message.empty() ||
                !std::isfinite(it->duration) || it->duration <= 0.0f;
            if (!malformed) {
                if (!std::isfinite(it->timer) || it->timer < 0.0f)
                    it->timer = 0.0f;
                if (advance) it->timer += dt;
            }
            if (malformed || it->timer >= it->duration) {
                it = notifications.erase(it);
                ++removed;
            } else {
                ++it;
            }
        }
        return removed;
    }

} // namespace Engine

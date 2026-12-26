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

    inline float ClampEditorStatusBarProgress(float progress) {
        if (!std::isfinite(progress) || progress < 0.0f) return 0.0f;
        if (progress > 1.0f) return 1.0f;
        return progress;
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

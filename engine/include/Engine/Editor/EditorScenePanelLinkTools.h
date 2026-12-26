#pragma once

/**
 * @file EditorScenePanelLinkTools.h
 * @brief 场景面板联动纯逻辑 — 选中事件到高亮/层级同步的 Fail-Closed 解析
 *
 * 面板之间不直接互相调用，全部经 ScenePanelMediator 转发。中介者需要判断
 * "这个事件名是场景、是场景组、还是根本不存在"，这类判定必须在触碰面板状态
 * 之前完成，否则未知名称会清空用户已有的高亮（虚假操作）。
 *
 * 本文件只做纯字符串/枚举判定，不依赖 ImGui 与任何面板实例，便于单测。
 */

#include "Engine/Types.h"
#include "Engine/Editor/ScenePanelMediator.h"

#include <cctype>
#include <functional>
#include <string>

namespace Engine {
namespace EditorScenePanelLink {

    // ── 高亮动作 ───────────────────────────────────────────────
    enum class HighlightAction : uint8 {
        None = 0,          ///< 保持当前高亮不变
        ClearHighlights,   ///< 清空高亮
        HighlightScene,    ///< 高亮单个场景
        HighlightGroup,    ///< 高亮整个场景组
    };

    struct HighlightRequest {
        HighlightAction action = HighlightAction::None;
        std::string     target;  ///< 仅在 HighlightScene / HighlightGroup 时有效
    };

    /// 名称长度上限：超长名称视为无效输入（防止把杂散内存当名称使用）。
    constexpr size_t kMaxPanelNameLength = 256;

    // ── 名称规范化 ────────────────────────────────────────────
    inline std::string TrimName(const std::string& name) {
        size_t begin = 0;
        size_t end = name.size();
        while (begin < end && std::isspace(static_cast<unsigned char>(name[begin])))
            ++begin;
        while (end > begin && std::isspace(static_cast<unsigned char>(name[end - 1])))
            --end;
        return name.substr(begin, end - begin);
    }

    /// 可用名称：去空白后非空、不超过长度上限、不含控制字符。
    inline bool IsUsableName(const std::string& name) {
        const std::string trimmed = TrimName(name);
        if (trimmed.empty() || trimmed.size() > kMaxPanelNameLength) return false;
        for (const char ch : trimmed) {
            const unsigned char u = static_cast<unsigned char>(ch);
            if (u < 0x20 || u == 0x7F) return false;
        }
        return true;
    }

    inline const char* SelectionSourceTag(SceneSelectionSource source) {
        switch (source) {
            case SceneSelectionSource::Hierarchy: return "Hierarchy";
            case SceneSelectionSource::Viewer:    return "Viewer";
            case SceneSelectionSource::Manager:   return "Manager";
            case SceneSelectionSource::External:  return "External";
            default:                              return "Unknown";
        }
    }

    // ── 高亮解析 ──────────────────────────────────────────────
    // 规则（全部 Fail-Closed，绝不对未知名称产生副作用）：
    //   Manager  : 组存在 -> HighlightGroup；否则场景存在 -> HighlightScene；否则清空
    //   Viewer   : 场景存在 -> HighlightScene；否则组存在 -> HighlightGroup；否则清空
    //   Hierarchy: 名称解析不到任何对象 -> None（选中物体不得清掉场景高亮）
    //   External : 同 Viewer，但解析不到时保持现状
    using NamePredicate = std::function<bool(const std::string&)>;

    inline HighlightRequest ResolveHighlightRequest(
        const SceneSelectionEvent& event,
        const NamePredicate& hasGroup,
        const NamePredicate& hasScene) {
        HighlightRequest request;
        const std::string name = TrimName(event.sceneName);

        if (!IsUsableName(name)) {
            // 空名称：查看器/管理器/外部的空选中表示"取消选中"，层级则只是选中了
            // 一个不带场景归属的物体，不应影响场景高亮。
            if (event.source != SceneSelectionSource::Hierarchy)
                request.action = HighlightAction::ClearHighlights;
            return request;
        }

        const bool groupKnown = hasGroup && hasGroup(name);
        const bool sceneKnown = hasScene && hasScene(name);

        switch (event.source) {
            case SceneSelectionSource::Manager:
                if (groupKnown) {
                    request.action = HighlightAction::HighlightGroup;
                    request.target = name;
                } else if (sceneKnown) {
                    request.action = HighlightAction::HighlightScene;
                    request.target = name;
                } else {
                    request.action = HighlightAction::ClearHighlights;
                }
                break;

            case SceneSelectionSource::Viewer:
            case SceneSelectionSource::External:
                if (sceneKnown) {
                    request.action = HighlightAction::HighlightScene;
                    request.target = name;
                } else if (groupKnown) {
                    request.action = HighlightAction::HighlightGroup;
                    request.target = name;
                } else {
                    request.action = (event.source == SceneSelectionSource::Viewer)
                                         ? HighlightAction::ClearHighlights
                                         : HighlightAction::None;
                }
                break;

            case SceneSelectionSource::Hierarchy:
            default:
                if (sceneKnown) {
                    request.action = HighlightAction::HighlightScene;
                    request.target = name;
                } else if (groupKnown) {
                    request.action = HighlightAction::HighlightGroup;
                    request.target = name;
                }
                break;
        }

        return request;
    }

    // ── 层级同步 ──────────────────────────────────────────────
    /// 只有来自层级之外（Gizmo/视图拾取/外部脚本）且携带对象名的选中才需要
    /// 反向高亮 Hierarchy；层级自身的选中已经就地更新，回灌会造成循环通知。
    inline bool WantsObjectSelection(const SceneSelectionEvent& event) {
        if (event.source == SceneSelectionSource::Hierarchy) return false;
        return IsUsableName(event.objectName);
    }

    /// Solo 模式需要有意义的场景名；空名称视为退出 Solo。
    inline bool IsSoloRequestValid(const std::string& sceneName, bool active) {
        return active && IsUsableName(sceneName);
    }

    /// 只有在场景查看器列表里主动点选场景时才把相机拉过去。层级/Gizmo 选中
    /// 物体时抢焦点会让用户丢失当前视角（主流 DCC 的约定是不移动相机）。
    inline bool WantsFocusOnScene(const SceneSelectionEvent& event) {
        return event.source == SceneSelectionSource::Viewer &&
               IsUsableName(event.sceneName);
    }

    inline const char* HighlightActionTag(HighlightAction action) {
        switch (action) {
            case HighlightAction::None:            return "None";
            case HighlightAction::ClearHighlights: return "ClearHighlights";
            case HighlightAction::HighlightScene:  return "HighlightScene";
            case HighlightAction::HighlightGroup:  return "HighlightGroup";
            default:                               return "Unknown";
        }
    }

    /// 诊断用一行摘要：动作 + 目标。
    inline std::string FormatHighlightRequest(const HighlightRequest& request) {
        std::string text = HighlightActionTag(request.action);
        if (request.action == HighlightAction::HighlightScene ||
            request.action == HighlightAction::HighlightGroup) {
            text += ":'";
            text += request.target;
            text += "'";
        }
        return text;
    }

    // ── 诊断输出 ──────────────────────────────────────────────
    inline std::string FormatSelectionSummary(const SceneSelectionEvent& event) {
        std::string summary = "[";
        summary += SelectionSourceTag(event.source);
        summary += "] scene='";
        summary += TrimName(event.sceneName);
        summary += "'";
        if (IsUsableName(event.objectName)) {
            summary += " object='";
            summary += TrimName(event.objectName);
            summary += "'";
        }
        if (event.objectId != 0) {
            summary += " id=";
            summary += std::to_string(event.objectId);
        }
        return summary;
    }

} // namespace EditorScenePanelLink
} // namespace Engine

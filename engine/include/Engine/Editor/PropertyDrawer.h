#pragma once

/**
 * @file PropertyDrawer.h
 * @brief 组件标题栏绘制
 *
 * 9.307 清理：此前的通用字段控件库（文本/资产引用/向量/布尔/枚举/
 * 颜色/状态标记/布局辅助，共 20+ 个助手）全仓没有外部消费者
 * （Inspector 使用自己的绘制代码），已删除。将来需要时随消费者
 * 一起重建，而不是保留不可达的 API 面。
 */

#include "Engine/Types.h"
#include <functional>

namespace Engine { namespace Inspector {

    /**
     * @brief 绘制组件标题栏（带启用/禁用 Toggle + 设置菜单）
     * @param name        组件显示名
     * @param enabled     启用状态（可为 nullptr）
     * @param contextMenu 设置齿轮菜单内容（可为 nullptr）
     * @return 组件是否展开
     */
    bool DrawComponentHeader(const char* name,
                             bool* enabled,
                             std::function<void()> contextMenu = nullptr);

}} // namespace Engine::Inspector

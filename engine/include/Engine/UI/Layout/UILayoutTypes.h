#pragma once

/**
 * @file UILayoutTypes.h
 * @brief 栈 B 布局内核的共享基础类型（UI-LAYOUT-1）
 *
 * 所有布局输入（轨道尺寸、gap、内缩、内容期望尺寸）都是**逻辑像素**；
 * 物理像素只在最终提交给渲染 / 视口时通过 UILayoutEnvironment::ToPixels 转换，
 * 避免"先乘再乘"的双重缩放。
 *
 * 该头文件无任何图形 API 依赖，UIGrid / UIFlex / UIAnchor / UIControl 共用。
 */

#include "Engine/Types.h"

namespace Engine {
namespace UI {

// ────────────────────────────────────────────────────────────
// 基础几何（逻辑像素；0,0 = 左上）
// ────────────────────────────────────────────────────────────

struct UIBounds {
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;

    float Right() const { return x + width; }
    float Bottom() const { return y + height; }
    bool IsEmpty() const { return width <= 0.0f || height <= 0.0f; }
};

/// 四边内缩（Unreal/Avalonia 同语义：padding / margin / safe area 共用）
struct UIThickness {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;

    UIThickness() = default;
    UIThickness(float uniform) : left(uniform), top(uniform), right(uniform), bottom(uniform) {}
    UIThickness(float horizontal, float vertical)
        : left(horizontal), top(vertical), right(horizontal), bottom(vertical) {}
    UIThickness(float l, float t, float r, float b)
        : left(l), top(t), right(r), bottom(b) {}

    float Horizontal() const { return left + right; }
    float Vertical() const { return top + bottom; }
};

/// 二维尺寸（Measure 的期望结果）
struct UISize {
    float width = 0.0f;
    float height = 0.0f;

    UISize() = default;
    UISize(float w, float h) : width(w), height(h) {}
};

// ────────────────────────────────────────────────────────────
// DPI + SafeArea 环境
// ────────────────────────────────────────────────────────────

struct UILayoutEnvironment {
    /// 1.0 = 96 DPI。与 GLFW glfwGetWindowContentScale 的语义一致。
    float dpiScale = 1.0f;

    /// 系统安全区（逻辑像素）：刘海/圆角/系统栏占位，按四边内缩表达。
    UIThickness safeArea;

    /// 逻辑像素 → 物理像素
    float ToPixels(float logical) const { return logical * dpiScale; }

    /// 物理像素 → 逻辑像素
    float ToLogical(float pixels) const { return dpiScale > 0.0f ? pixels / dpiScale : pixels; }

    /// 把安全区换算成物理像素内缩
    UIThickness SafeAreaInPixels() const {
        const float s = (dpiScale > 0.0f) ? dpiScale : 1.0f;
        return UIThickness(safeArea.left * s, safeArea.top * s,
                           safeArea.right * s, safeArea.bottom * s);
    }

    /// 用安全区裁剪窗口矩形（返回可用绘制区；负尺寸夹到 0）
    UIBounds ApplySafeArea(const UIBounds& frame) const {
        const UIThickness inset = SafeAreaInPixels();
        const float w = frame.width - inset.Horizontal();
        const float h = frame.height - inset.Vertical();
        return UIBounds{frame.x + inset.left, frame.y + inset.top,
                        (w > 0.0f) ? w : 0.0f, (h > 0.0f) ? h : 0.0f};
    }
};

/// 把 padding 应用到矩形内部（负尺寸夹到 0）
inline UIBounds UIDeflate(const UIBounds& box, const UIThickness& padding) {
    const float w = box.width - padding.Horizontal();
    const float h = box.height - padding.Vertical();
    return UIBounds{box.x + padding.left, box.y + padding.top,
                    (w > 0.0f) ? w : 0.0f, (h > 0.0f) ? h : 0.0f};
}

/// margin 向外扩张（用于子项布局框与父容器对齐）
inline UIBounds UIInflate(const UIBounds& box, const UIThickness& margin) {
    return UIBounds{box.x - margin.left, box.y - margin.top,
                    box.width + margin.Horizontal(), box.height + margin.Vertical()};
}

} // namespace UI
} // namespace Engine

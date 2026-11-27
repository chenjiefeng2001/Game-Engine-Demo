#pragma once

/**
 * @file UIAnchor.h
 * @brief 锚点布局（栈 B：UI-LAYOUT-1）
 *
 * 语义对齐 Unreal UMG Anchors / Avalonia RelativePanel 的核心子集：
 *   子项用"锚点归一化坐标"贴住父容器的某一点或某一条边，
 *   同时用 offset + size 组合出四种模式：
 *
 *     - TopLeft      ：锚点 = 左上角，width/height 即固定尺寸
 *     - Fill         ：四边锚点各自贴边，几何 = 父容器 + 四边 offset
 *     - StretchX     ：水平方向拉伸（贴左右边），垂直按 top 锚点 + height
 *     - StretchY     ：垂直方向拉伸（贴上下边），水平按 left 锚点 + width
 *     - Center       ：锚点 = 中心，按 offset 平移
 *
 * 坐标系：全部逻辑像素；父容器 bounds 由调用方传入。物理像素由
 * UILayoutEnvironment::ToPixels 在提交时转换。
 *
 * 该内核无任何图形 API 依赖。
 */

#include "Engine/UI/Layout/UILayoutTypes.h"

namespace Engine {
namespace UI {

/// 锚点模式（决定哪些轴跟随父容器、哪些轴用固定尺寸）
enum class UIAnchorMode : uint8 {
    TopLeft = 0,
    Fill = 1,
    StretchX = 2,
    StretchY = 3,
    Center = 4,
};

/// 归一化锚点（0 = 父容器左/上边，1 = 右/下边）
struct UIAnchorPoints {
    float minX = 0.0f;
    float minY = 0.0f;
    float maxX = 1.0f;
    float maxY = 1.0f;

    static UIAnchorPoints TopLeft() { return UIAnchorPoints{0.0f, 0.0f, 0.0f, 0.0f}; }
    static UIAnchorPoints Center() { return UIAnchorPoints{0.5f, 0.5f, 0.5f, 0.5f}; }
    static UIAnchorPoints Fill() { return UIAnchorPoints{0.0f, 0.0f, 1.0f, 1.0f}; }
    static UIAnchorPoints StretchX() { return UIAnchorPoints{0.0f, 0.0f, 1.0f, 0.0f}; }
    static UIAnchorPoints StretchY() { return UIAnchorPoints{0.0f, 0.0f, 0.0f, 1.0f}; }
};

/// 子项锚点描述：模式 + 四边 offset + 固定尺寸
struct UIAnchorSpec {
    UIAnchorMode mode = UIAnchorMode::TopLeft;
    UIAnchorPoints anchors = UIAnchorPoints::TopLeft();

    /// 相对锚点的四边偏移（逻辑像素）。TopLeft/Fill 模式用 left/top；
    /// StretchX 用 left + right；StretchY 用 top + bottom。
    UIThickness offset;

    /// 固定尺寸（逻辑像素）。仅在某轴不跟随时生效。
    float width = 0.0f;
    float height = 0.0f;

    static UIAnchorSpec Fill(float inset = 0.0f) {
        UIAnchorSpec spec;
        spec.mode = UIAnchorMode::Fill;
        spec.anchors = UIAnchorPoints::Fill();
        spec.offset = UIThickness(inset);
        return spec;
    }
    static UIAnchorSpec TopLeft(float x, float y, float w, float h) {
        UIAnchorSpec spec;
        spec.mode = UIAnchorMode::TopLeft;
        spec.anchors = UIAnchorPoints::TopLeft();
        spec.offset = UIThickness(x, y, 0.0f, 0.0f);
        spec.width = w;
        spec.height = h;
        return spec;
    }
    static UIAnchorSpec Center(float dx, float dy, float w, float h) {
        UIAnchorSpec spec;
        spec.mode = UIAnchorMode::Center;
        spec.anchors = UIAnchorPoints::Center();
        spec.offset = UIThickness(dx, dy, 0.0f, 0.0f);
        spec.width = w;
        spec.height = h;
        return spec;
    }
};

class UIAnchor {
public:
    struct Entry {
        UIAnchorSpec spec;
        UIBounds bounds;
        bool arranged = false;
    };

    UIAnchor() = default;

    /// 追加锚定项；返回索引
    int32 AddItem(const UIAnchorSpec& spec);
    void ClearItems();
    int32 GetItemCount() const { return static_cast<int32>(m_Items.size()); }

    // ── 脏标记（与 UIGrid/UIFlex 一致的两阶段语义） ──
    void MarkMeasureDirty();
    void MarkArrangeDirty();
    bool IsDirty() const { return m_ArrangeDirty; }
    uint32 GetArrangePassCount() const { return m_ArrangePassCount; }

    /// 单阶段布局：锚点不需要"内容测尺寸"，直接由父 bounds 求解（仍保留脏标记
    /// 以便和 Grid/Flex 共享调用约定：设脏 → Solve → 清脏）。
    /// @param container 父容器 bounds（逻辑像素）
    bool Solve(const UIBounds& container);

    UIBounds GetItemBounds(int32 index) const;
    bool IsItemArranged(int32 index) const;

    /// 当前容器 bounds（Solve 入参的缓存）
    const UIBounds& GetContainerBounds() const { return m_ContainerBounds; }

private:
    UIBounds ResolveBounds(const UIAnchorSpec& spec) const;

    std::vector<Entry> m_Items;
    UIBounds m_ContainerBounds;
    bool m_ArrangeDirty = true;
    uint32 m_ArrangePassCount = 0;
};

} // namespace UI
} // namespace Engine

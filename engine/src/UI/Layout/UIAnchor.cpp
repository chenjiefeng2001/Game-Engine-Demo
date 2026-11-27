#include "Engine/UI/Layout/UIAnchor.h"

namespace Engine {
namespace UI {

int32 UIAnchor::AddItem(const UIAnchorSpec& spec) {
    Entry entry;
    entry.spec = spec;
    m_Items.push_back(entry);
    MarkMeasureDirty();
    return static_cast<int32>(m_Items.size()) - 1;
}

void UIAnchor::ClearItems() {
    if (m_Items.empty()) return;
    m_Items.clear();
    MarkMeasureDirty();
}

void UIAnchor::MarkMeasureDirty() {
    m_ArrangeDirty = true;
}

void UIAnchor::MarkArrangeDirty() {
    m_ArrangeDirty = true;
}

bool UIAnchor::Solve(const UIBounds& container) {
    m_ContainerBounds = container;
    // 无脏标记也重算（锚点是纯函数，成本是 O(n) 乘法）；但计数只统计真实 pass。
    for (Entry& entry : m_Items) {
        entry.bounds = ResolveBounds(entry.spec);
        entry.arranged = !entry.bounds.IsEmpty();
    }
    m_ArrangeDirty = false;
    ++m_ArrangePassCount;
    return true;
}

UIBounds UIAnchor::ResolveBounds(const UIAnchorSpec& spec) const {
    const UIBounds& c = m_ContainerBounds;

    // 锚点参照系：把归一化锚点换算成父容器内的绝对坐标。
    const float anchorMinX = c.x + c.width * spec.anchors.minX;
    const float anchorMinY = c.y + c.height * spec.anchors.minY;
    const float anchorMaxX = c.x + c.width * spec.anchors.maxX;
    const float anchorMaxY = c.y + c.height * spec.anchors.maxY;

    const float left = anchorMinX + spec.offset.left;
    const float top = anchorMinY + spec.offset.top;
    const float right = anchorMaxX - spec.offset.right;
    const float bottom = anchorMaxY - spec.offset.bottom;

    float width = 0.0f;
    float height = 0.0f;

    switch (spec.mode) {
        case UIAnchorMode::Fill:
            width = right - left;
            height = bottom - top;
            break;

        case UIAnchorMode::StretchX: {
            // 水平贴左右边（含 offset），垂直用 top 锚点 + 固定高度
            const float stretchedWidth = (c.x + c.width) - spec.offset.right - left;
            width = stretchedWidth;
            height = spec.height;
            break;
        }

        case UIAnchorMode::StretchY: {
            const float stretchedHeight = (c.y + c.height) - spec.offset.bottom - top;
            width = spec.width;
            height = stretchedHeight;
            break;
        }

        case UIAnchorMode::Center:
            // 锚点 = 中心，按 offset 平移后再以自身尺寸居中
            width = spec.width;
            height = spec.height;
            break;

        case UIAnchorMode::TopLeft:
        default:
            width = spec.width;
            height = spec.height;
            break;
    }

    if (width < 0.0f) width = 0.0f;
    if (height < 0.0f) height = 0.0f;

    // Center 模式下 left/top 已经是"半个自身尺寸 + offset"，需要回退半个自身。
    if (spec.mode == UIAnchorMode::Center) {
        return UIBounds{left - width * 0.5f, top - height * 0.5f, width, height};
    }
    return UIBounds{left, top, width, height};
}

UIBounds UIAnchor::GetItemBounds(int32 index) const {
    if (index < 0 || index >= GetItemCount()) return UIBounds{};
    return m_Items[static_cast<size_t>(index)].bounds;
}

bool UIAnchor::IsItemArranged(int32 index) const {
    if (index < 0 || index >= GetItemCount()) return false;
    return m_Items[static_cast<size_t>(index)].arranged;
}

} // namespace UI
} // namespace Engine

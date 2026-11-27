#include "Engine/UI/Layout/UIControl.h"

namespace Engine {
namespace UI {

namespace {

float ClampNonNegative(float v) { return (v > 0.0f) ? v : 0.0f; }

} // namespace

// ────────────────────────────────────────────────────────────
// 生命周期
// ────────────────────────────────────────────────────────────

UIControl::UIControl(std::string id) : m_Id(std::move(id)) {}

UIControl::~UIControl() = default;

// ────────────────────────────────────────────────────────────
// 树结构
// ────────────────────────────────────────────────────────────

UIControl* UIControl::AddChild(std::unique_ptr<UIControl> child) {
    if (!child) return nullptr;
    child->m_Parent = this;
    UIControl* raw = child.get();
    m_Children.push_back(std::move(child));
    MarkMeasureDirty();
    return raw;
}

UIControl* UIControl::AddChild(std::string id) {
    return AddChild(std::make_unique<UIControl>(std::move(id)));
}

bool UIControl::RemoveChild(const UIControl* child) {
    for (auto it = m_Children.begin(); it != m_Children.end(); ++it) {
        if (it->get() == child) {
            it->get()->m_Parent = nullptr;
            m_Children.erase(it);
            MarkMeasureDirty();
            return true;
        }
    }
    return false;
}

void UIControl::ClearChildren() {
    if (m_Children.empty()) return;
    for (auto& child : m_Children) child->m_Parent = nullptr;
    m_Children.clear();
    MarkMeasureDirty();
}

UIControl* UIControl::GetChild(int32 index) {
    if (index < 0 || index >= GetChildCount()) return nullptr;
    return m_Children[static_cast<size_t>(index)].get();
}

UIControl* UIControl::Find(const std::string& id) {
    if (m_Id == id) return this;
    for (const auto& child : m_Children) {
        if (UIControl* found = child->Find(id)) return found;
    }
    return nullptr;
}

void UIControl::CollapseBounds() {
    m_Bounds = UIBounds{};
    m_ContentBounds = UIBounds{};
    m_ArrangeDirty = false;
    for (const auto& child : m_Children) child->CollapseBounds();
}

int32 UIControl::CountNodes() const {
    int32 count = 1;
    for (const auto& child : m_Children) count += child->CountNodes();
    return count;
}

// ────────────────────────────────────────────────────────────
// 配置
// ────────────────────────────────────────────────────────────

void UIControl::SetLayout(UIControlLayout layout) {
    if (m_Layout == layout) return;
    m_Layout = layout;
    MarkMeasureDirty();
}

void UIControl::SetStyle(const UIControlStyle& style) {
    m_Style = style;
    MarkMeasureDirty();
}

void UIControl::SetVisible(bool visible) {
    if (m_Visible == visible) return;
    m_Visible = visible;
    // 可见性变化改变父容器分配（Grid/Flex 都需要跳过隐藏项）
    MarkMeasureDirty();
}

void UIControl::SetPreferredSize(float width, float height) {
    const float w = ClampNonNegative(width);
    const float h = ClampNonNegative(height);
    if (m_PreferredWidth == w && m_PreferredHeight == h) return;
    m_PreferredWidth = w;
    m_PreferredHeight = h;
    MarkMeasureDirty();
}

void UIControl::SetGridDefinition(const UIGrid::Definition& definition) {
    m_GridDefinition = definition;
    m_Grid.SetDefinition(definition);
    MarkMeasureDirty();
}

void UIControl::SetFlexDefinition(const UIFlex::Definition& definition) {
    m_FlexDefinition = definition;
    m_Flex.SetDefinition(definition);
    MarkMeasureDirty();
}

void UIControl::SetAnchorMode(UIAnchorMode mode) {
    if (m_AnchorMode == mode) return;
    m_AnchorMode = mode;
    MarkMeasureDirty();
}

// ────────────────────────────────────────────────────────────
// 脏标记（向上冒泡）
// ────────────────────────────────────────────────────────────

void UIControl::MarkMeasureDirty() {
    // 已经是 measure+arrange 双脏的节点，其祖先必然也已经脏了（冒泡不变式），
    // 直接短路，避免深树里每次 set 都走到根。
    if (m_MeasureDirty && m_ArrangeDirty) return;
    m_MeasureDirty = true;
    m_ArrangeDirty = true;
    if (m_Parent) m_Parent->MarkMeasureDirty();
}

void UIControl::MarkArrangeDirty() {
    if (m_ArrangeDirty) return;
    m_ArrangeDirty = true;
    if (m_Parent) m_Parent->MarkArrangeDirty();
}

// ────────────────────────────────────────────────────────────
// Measure
// ────────────────────────────────────────────────────────────

UISize UIControl::Measure(float availableWidth, float availableHeight) {
    if (!m_Visible) return UISize{0.0f, 0.0f};

    const float innerW = ClampNonNegative(availableWidth - m_Style.margin.Horizontal());
    const float innerH = ClampNonNegative(availableHeight - m_Style.margin.Vertical());

    const UISize own = MeasureSelf(innerW, innerH);
    const UISize children = MeasureChildren(innerW, innerH);

    UISize result;
    result.width = (own.width > children.width) ? own.width : children.width;
    result.height = (own.height > children.height) ? own.height : children.height;

    m_MeasureDirty = false;
    ++m_MeasurePassCount;
    return result;
}

UISize UIControl::MeasureSelf(float availableWidth, float availableHeight) {
    (void)availableWidth;
    (void)availableHeight;
    // 叶子/容器的"自身"尺寸：优先显式 preferred size，否则由子项撑开。
    return UISize{ClampNonNegative(m_PreferredWidth), ClampNonNegative(m_PreferredHeight)};
}

UISize UIControl::MeasureChildren(float availableWidth, float availableHeight) {
    // 1) 先量所有可见子项（父内容区作为可用空间）
    std::vector<UISize> childSizes(m_Children.size());
    for (size_t i = 0; i < m_Children.size(); ++i) {
        UIControl& child = *m_Children[i];
        childSizes[i] = child.IsVisible() ? child.Measure(availableWidth, availableHeight)
                                         : UISize{0.0f, 0.0f};
    }

    switch (m_Layout) {
        case UIControlLayout::Grid: {
            m_Grid.SetDefinition(m_GridDefinition);
            m_Grid.ClearItems(); // 每次 Measure 重建：子节点集合可能已变化
            for (size_t i = 0; i < m_Children.size(); ++i) {
                UIControl& child = *m_Children[i];
                if (!child.IsVisible()) continue;
                m_Grid.AddItem(UIGridPlacement{child.m_Style.row, child.m_Style.column,
                                               child.m_Style.rowSpan, child.m_Style.columnSpan},
                               childSizes[i].width, childSizes[i].height);
            }
            m_Grid.Measure(availableWidth, availableHeight);
            const UIBounds content = m_Grid.GetContentBounds();
            return UISize{ClampNonNegative(content.width + m_Style.padding.Horizontal()),
                          ClampNonNegative(content.height + m_Style.padding.Vertical())};
        }

        case UIControlLayout::Flex: {
            m_Flex.SetDefinition(m_FlexDefinition);
            m_Flex.ClearItems();
            for (size_t i = 0; i < m_Children.size(); ++i) {
                UIControl& child = *m_Children[i];
                if (!child.IsVisible()) continue;
                m_Flex.AddItem(child.m_Style.flex, childSizes[i].width, childSizes[i].height);
            }
            m_Flex.Measure(availableWidth, availableHeight);
            const UIBounds content = m_Flex.GetContentBounds();
            return UISize{ClampNonNegative(content.width + m_Style.padding.Horizontal()),
                          ClampNonNegative(content.height + m_Style.padding.Vertical())};
        }

        case UIControlLayout::Anchor: {
            float maxW = 0.0f;
            float maxH = 0.0f;
            for (size_t i = 0; i < m_Children.size(); ++i) {
                if (!m_Children[i]->IsVisible()) continue;
                if (childSizes[i].width > maxW) maxW = childSizes[i].width;
                if (childSizes[i].height > maxH) maxH = childSizes[i].height;
            }
            return UISize{ClampNonNegative(maxW + m_Style.padding.Horizontal()),
                          ClampNonNegative(maxH + m_Style.padding.Vertical())};
        }

        case UIControlLayout::None:
        default: {
            float maxW = 0.0f;
            float maxH = 0.0f;
            for (size_t i = 0; i < m_Children.size(); ++i) {
                if (!m_Children[i]->IsVisible()) continue;
                if (childSizes[i].width > maxW) maxW = childSizes[i].width;
                if (childSizes[i].height > maxH) maxH = childSizes[i].height;
            }
            return UISize{ClampNonNegative(maxW + m_Style.padding.Horizontal()),
                          ClampNonNegative(maxH + m_Style.padding.Vertical())};
        }
    }
}

// ────────────────────────────────────────────────────────────
// Arrange
// ────────────────────────────────────────────────────────────

bool UIControl::Arrange(const UIBounds& bounds) {
    if (!m_Visible) {
        // 隐藏节点不保留旧 bounds：否则调用方读到的"最后已知位置"会让
        // 命中测试 / 绘制裁剪误以为它还占空间。
        m_Bounds = UIBounds{};
        m_ContentBounds = UIBounds{};
        m_ArrangeDirty = false;
        return false;
    }

    m_Bounds = bounds;
    m_ContentBounds = UIDeflate(bounds, m_Style.padding);

    ArrangeChildren(m_ContentBounds);

    m_ArrangeDirty = false;
    ++m_ArrangePassCount;
    return true;
}

namespace {

/// 把父容器分配框按子项的 align 收窄/居中（含子项自身 margin）。
/// Non-Stretch 时优先用子项自己的 preferred size；preferred 为 0 才铺满。
UIBounds ApplyAlign(const UIBounds& cell, const UIControl& child) {
    const UIControlStyle& style = child.GetStyle();

    const float availW = (cell.width > style.margin.Horizontal())
                             ? (cell.width - style.margin.Horizontal()) : 0.0f;
    const float availH = (cell.height > style.margin.Vertical())
                             ? (cell.height - style.margin.Vertical()) : 0.0f;
    if (availW <= 0.0f || availH <= 0.0f) {
        return UIBounds{cell.x + style.margin.left, cell.y + style.margin.top, 0.0f, 0.0f};
    }

    float w = availW;
    float h = availH;
    float x = cell.x + style.margin.left;
    float y = cell.y + style.margin.top;

    if (style.horizontalAlign != UIControlAlign::Stretch) {
        const float preferred = child.GetPreferredWidth();
        if (preferred > 0.0f) w = (preferred < availW) ? preferred : availW;
        if (style.horizontalAlign == UIControlAlign::Center) x += (availW - w) * 0.5f;
        else if (style.horizontalAlign == UIControlAlign::End) x += availW - w;
    }

    if (style.verticalAlign != UIControlAlign::Stretch) {
        const float preferred = child.GetPreferredHeight();
        if (preferred > 0.0f) h = (preferred < availH) ? preferred : availH;
        if (style.verticalAlign == UIControlAlign::Center) y += (availH - h) * 0.5f;
        else if (style.verticalAlign == UIControlAlign::End) y += availH - h;
    }

    return UIBounds{x, y, w, h};
}

} // namespace

void UIControl::ArrangeChildren(const UIBounds& content) {
    switch (m_Layout) {
        case UIControlLayout::Grid: {
            m_Grid.Arrange(content.x, content.y);
            int32 arrangedIndex = 0;
            for (const auto& childPtr : m_Children) {
                UIControl& child = *childPtr;
                if (!child.IsVisible()) { child.CollapseBounds(); continue; }
                const UIBounds cell = m_Grid.GetItemBounds(arrangedIndex);
                ++arrangedIndex;
                if (cell.IsEmpty()) {
                    child.Arrange(UIBounds{content.x, content.y, 0.0f, 0.0f});
                } else {
                    child.Arrange(ApplyAlign(cell, child));
                }
            }
            break;
        }

        case UIControlLayout::Flex: {
            m_Flex.Arrange(content.x, content.y);
            int32 arrangedIndex = 0;
            for (const auto& childPtr : m_Children) {
                UIControl& child = *childPtr;
                if (!child.IsVisible()) { child.CollapseBounds(); continue; }
                const UIBounds cell = m_Flex.GetItemBounds(arrangedIndex);
                ++arrangedIndex;
                if (cell.IsEmpty()) {
                    child.Arrange(UIBounds{content.x, content.y, 0.0f, 0.0f});
                } else {
                    child.Arrange(ApplyAlign(cell, child));
                }
            }
            break;
        }

        case UIControlLayout::Anchor: {
            UIAnchor anchor;
            for (const auto& childPtr : m_Children) {
                if (!childPtr->IsVisible()) continue;
                anchor.AddItem(childPtr->m_Style.anchor);
            }
            anchor.Solve(content);
            int32 arrangedIndex = 0;
            for (const auto& childPtr : m_Children) {
                UIControl& child = *childPtr;
                if (!child.IsVisible()) { child.CollapseBounds(); continue; }
                child.Arrange(anchor.GetItemBounds(arrangedIndex));
                ++arrangedIndex;
            }
            break;
        }

        case UIControlLayout::None:
        default: {
            // 叶子容器：子项自上而下堆叠（互不重叠的退化行为，避免隐式重叠）
            float cursorY = content.y;
            for (const auto& childPtr : m_Children) {
                UIControl& child = *childPtr;
                if (!child.IsVisible()) { child.CollapseBounds(); continue; }
                const UIBounds cell{content.x, cursorY, child.m_PreferredWidth, child.m_PreferredHeight};
                child.Arrange(cell);
                cursorY += child.m_Bounds.height;
            }
            break;
        }
    }
}

// ────────────────────────────────────────────────────────────
// UIControlRoot
// ────────────────────────────────────────────────────────────

UIControlRoot::UIControlRoot(std::unique_ptr<UIControl> rootControl)
    : m_Root(std::move(rootControl)) {}

void UIControlRoot::SetRoot(std::unique_ptr<UIControl> rootControl) {
    m_Root = std::move(rootControl);
    m_LayoutPassCount = 0;
}

void UIControlRoot::SetViewport(float logicalWidth, float logicalHeight,
                                const UILayoutEnvironment& env) {
    const float w = ClampNonNegative(logicalWidth);
    const float h = ClampNonNegative(logicalHeight);
    if (m_ViewportWidth == w && m_ViewportHeight == h && m_Environment.dpiScale == env.dpiScale) {
        return; // 尺寸与 DPI 都没变，不设脏
    }
    m_ViewportWidth = w;
    m_ViewportHeight = h;
    m_Environment = env;
    if (m_Root) m_Root->MarkMeasureDirty();
}

UIBounds UIControlRoot::GetSafeContentBounds() const {
    return m_Environment.ApplySafeArea(UIBounds{0.0f, 0.0f, m_ViewportWidth, m_ViewportHeight});
}

bool UIControlRoot::Layout() {
    if (!m_Root) return false;

    const UIBounds safe = GetSafeContentBounds();
    bool didAnything = false;

    if (m_Root->IsMeasureDirty()) {
        m_Root->Measure(safe.width, safe.height);
        didAnything = true;
    }
    if (m_Root->IsArrangeDirty()) {
        m_Root->Arrange(safe);
        didAnything = true;
    }
    if (didAnything) ++m_LayoutPassCount;
    return didAnything;
}

} // namespace UI
} // namespace Engine

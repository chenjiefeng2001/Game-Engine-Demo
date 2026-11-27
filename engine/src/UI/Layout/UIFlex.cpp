#include "Engine/UI/Layout/UIFlex.h"

namespace Engine {
namespace UI {

UIFlex::Definition MakeFlexDefinition(UIFlexDirection direction,
                                      UIFlexJustify justify,
                                      UIFlexAlign align,
                                      float mainGap) {
    UIFlex::Definition definition;
    definition.direction = direction;
    definition.justify = justify;
    definition.align = align;
    definition.mainGap = (mainGap > 0.0f) ? mainGap : 0.0f;
    return definition;
}

void UIFlex::SetDefinition(const Definition& definition) {
    m_Definition = definition;
    if (m_Definition.mainGap < 0.0f) m_Definition.mainGap = 0.0f;
    if (m_Definition.crossGap < 0.0f) m_Definition.crossGap = 0.0f;
    MarkMeasureDirty();
}

int32 UIFlex::AddItem(const UIFlexItemSpec& spec, float contentWidth, float contentHeight) {
    Item item;
    item.spec = spec;
    if (item.spec.grow < 0.0f) item.spec.grow = 0.0f;
    if (item.spec.shrink < 0.0f) item.spec.shrink = 0.0f;
    if (item.spec.maxMain < 0.0f) item.spec.maxMain = 0.0f;
    item.contentWidth = (contentWidth > 0.0f) ? contentWidth : 0.0f;
    item.contentHeight = (contentHeight > 0.0f) ? contentHeight : 0.0f;
    m_Items.push_back(item);
    MarkMeasureDirty();
    return static_cast<int32>(m_Items.size()) - 1;
}

void UIFlex::SetItemContentSize(int32 index, float contentWidth, float contentHeight) {
    if (index < 0 || index >= GetItemCount()) return;
    const float w = (contentWidth > 0.0f) ? contentWidth : 0.0f;
    const float h = (contentHeight > 0.0f) ? contentHeight : 0.0f;
    Item& item = m_Items[static_cast<size_t>(index)];
    if (item.contentWidth == w && item.contentHeight == h) return;
    item.contentWidth = w;
    item.contentHeight = h;
    MarkMeasureDirty();
}

void UIFlex::ClearItems() {
    if (m_Items.empty()) return;
    m_Items.clear();
    MarkMeasureDirty();
}

void UIFlex::MarkMeasureDirty() {
    m_MeasureDirty = true;
    m_ArrangeDirty = true;
}

void UIFlex::MarkArrangeDirty() {
    m_ArrangeDirty = true;
}

// ────────────────────────────────────────────────────────────
// 阶段 1：Measure
// ────────────────────────────────────────────────────────────

bool UIFlex::Measure(float availableWidth, float availableHeight) {
    const float availableW = (availableWidth > 0.0f) ? availableWidth : 0.0f;
    const float availableH = (availableHeight > 0.0f) ? availableHeight : 0.0f;

    if (!m_MeasureDirty && m_Measured &&
        m_LastAvailableWidth == availableW && m_LastAvailableHeight == availableH) {
        return false; // 复用上一轮主轴分配
    }

    BuildLines(MainAvailable(availableW, availableH));

    const float mainAvailable = MainAvailable(availableW, availableH);

    for (int32 line = 0; line < m_LineCount; ++line) {
        const int32 first = m_LineFirstItem[static_cast<size_t>(line)];
        const int32 count = m_LineItemCount[static_cast<size_t>(line)];
        const float gaps = m_Definition.mainGap * static_cast<float>(count > 0 ? count - 1 : 0);

        // ── 1) 按 basis 求初值 ──
        float used = 0.0f;
        float totalGrow = 0.0f;
        float totalShrinkWeight = 0.0f;
        for (int32 i = first; i < first + count; ++i) {
            Item& item = m_Items[static_cast<size_t>(i)];
            float mainSize = 0.0f;
            switch (item.spec.basis) {
                case UIFlexBasis::Fixed:
                    mainSize = (item.spec.basisValue > 0.0f) ? item.spec.basisValue : 0.0f;
                    break;
                case UIFlexBasis::Percent:
                    mainSize = mainAvailable * ((item.spec.basisValue > 0.0f)
                                                    ? item.spec.basisValue
                                                    : 0.0f);
                    break;
                case UIFlexBasis::Auto:
                default:
                    mainSize = MainOf(item.contentWidth, item.contentHeight);
                    break;
            }
            if (mainSize < item.spec.minMain) mainSize = item.spec.minMain;
            if (item.spec.maxMain > 0.0f && mainSize > item.spec.maxMain) mainSize = item.spec.maxMain;
            item.mainSize = mainSize;
            used += mainSize;
            if (item.spec.grow > 0.0f) totalGrow += item.spec.grow;
            if (item.spec.shrink > 0.0f) totalShrinkWeight += item.spec.shrink * mainSize;
        }

        // ── 2) grow / shrink ──
        const float free = mainAvailable - used - gaps;
        if (free > 0.0f && totalGrow > 0.0f) {
            float consumed = 0.0f;
            int32 lastGrow = -1;
            for (int32 i = first; i < first + count; ++i) {
                if (m_Items[static_cast<size_t>(i)].spec.grow > 0.0f) lastGrow = i;
            }
            for (int32 i = first; i < first + count; ++i) {
                Item& item = m_Items[static_cast<size_t>(i)];
                if (item.spec.grow <= 0.0f) continue;
                float add = (i == lastGrow) ? (free - consumed)
                                            : free * (item.spec.grow / totalGrow);
                if (add < 0.0f) add = 0.0f;
                item.mainSize += add;
                if (item.spec.maxMain > 0.0f && item.mainSize > item.spec.maxMain) {
                    item.mainSize = item.spec.maxMain;
                }
                consumed += add;
            }
        } else if (free < 0.0f && totalShrinkWeight > 0.0f) {
            const float deficit = -free;
            float consumed = 0.0f;
            for (int32 i = first; i < first + count; ++i) {
                Item& item = m_Items[static_cast<size_t>(i)];
                if (item.spec.shrink <= 0.0f) continue;
                const float weight = item.spec.shrink * item.mainSize;
                float cut = deficit * (weight / totalShrinkWeight);
                if (consumed + cut > deficit) cut = deficit - consumed;
                float floorSize = item.spec.minMain;
                if (floorSize > item.mainSize) floorSize = item.mainSize;
                const float target = (item.mainSize - cut > floorSize) ? item.mainSize - cut : floorSize;
                consumed += item.mainSize - target;
                item.mainSize = target;
            }
        }

        // ── 3) 记录本行主轴占用（含 gap） ─־
        float lineUsed = gaps;
        for (int32 i = first; i < first + count; ++i) {
            lineUsed += m_Items[static_cast<size_t>(i)].mainSize;
        }
        m_LineMainSize[static_cast<size_t>(line)] = lineUsed;
    }

    // ── 4) 交叉轴尺寸 ──
    // CSS 语义：单行（NoWrap）时行交叉轴 = 容器交叉轴，Stretch 才能真正"拉满"；
    // 多行（Wrap）时每行高度由该行内容决定（否则最后一行会溢出容器）。
    const float crossAvailable = CrossOf(availableW, availableH);
    const bool singleLine = (m_Definition.wrap == UIFlexWrap::NoWrap);

    float crossCursor = 0.0f;
    float widestLine = 0.0f;
    for (int32 line = 0; line < m_LineCount; ++line) {
        const int32 first = m_LineFirstItem[static_cast<size_t>(line)];
        const int32 count = m_LineItemCount[static_cast<size_t>(line)];
        float lineCross = 0.0f;
        for (int32 i = first; i < first + count; ++i) {
            const float cross = CrossOf(m_Items[static_cast<size_t>(i)].contentWidth,
                                        m_Items[static_cast<size_t>(i)].contentHeight);
            if (cross > lineCross) lineCross = cross;
        }
        if (singleLine && crossAvailable > lineCross) lineCross = crossAvailable;
        m_LineCrossSize[static_cast<size_t>(line)] = lineCross;
        for (int32 i = first; i < first + count; ++i) {
            Item& item = m_Items[static_cast<size_t>(i)];
            item.crossSize = (m_Definition.align == UIFlexAlign::Stretch)
                                 ? lineCross
                                 : CrossOf(item.contentWidth, item.contentHeight);
        }
        if (m_LineMainSize[static_cast<size_t>(line)] > widestLine) {
            widestLine = m_LineMainSize[static_cast<size_t>(line)];
        }
        crossCursor += lineCross;
        if (line + 1 < m_LineCount) crossCursor += m_Definition.crossGap;
    }

    if (m_Definition.direction == UIFlexDirection::Row) {
        m_ContentBounds = UIBounds{0.0f, 0.0f, widestLine, crossCursor};
    } else {
        m_ContentBounds = UIBounds{0.0f, 0.0f, crossCursor, widestLine};
    }

    m_LastAvailableWidth = availableW;
    m_LastAvailableHeight = availableH;
    m_Measured = true;
    m_MeasureDirty = false;
    m_ArrangeDirty = true;
    ++m_MeasurePassCount;
    return true;
}

void UIFlex::BuildLines(float mainAvailable) {
    m_LineFirstItem.clear();
    m_LineItemCount.clear();
    m_LineMainSize.clear();
    m_LineCrossSize.clear();
    m_LineCount = 0;

    const int32 itemCount = GetItemCount();
    if (itemCount == 0) return;

    const bool wrap = (m_Definition.wrap == UIFlexWrap::Wrap);
    int32 first = 0;
    float usedMain = 0.0f;

    for (int32 i = 0; i < itemCount; ++i) {
        Item& item = m_Items[static_cast<size_t>(i)];
        float mainGuess = 0.0f;
        switch (item.spec.basis) {
            case UIFlexBasis::Fixed:
                mainGuess = (item.spec.basisValue > 0.0f) ? item.spec.basisValue : 0.0f;
                break;
            case UIFlexBasis::Percent:
                mainGuess = mainAvailable * ((item.spec.basisValue > 0.0f) ? item.spec.basisValue : 0.0f);
                break;
            case UIFlexBasis::Auto:
            default:
                mainGuess = MainOf(item.contentWidth, item.contentHeight);
                break;
        }
        if (mainGuess < item.spec.minMain) mainGuess = item.spec.minMain;

        const float gapBefore = (i > first) ? m_Definition.mainGap : 0.0f;
        if (wrap && i > first && (usedMain + gapBefore + mainGuess) > mainAvailable + 0.0001f) {
            // 收束当前行，从 i 起新开一行
            m_LineFirstItem.push_back(first);
            m_LineItemCount.push_back(i - first);
            first = i;
            usedMain = mainGuess;
        } else {
            usedMain += gapBefore + mainGuess;
        }
    }
    m_LineFirstItem.push_back(first);
    m_LineItemCount.push_back(itemCount - first);

    m_LineCount = static_cast<int32>(m_LineFirstItem.size());
    for (int32 line = 0; line < m_LineCount; ++line) {
        m_LineMainSize.push_back(0.0f);
        m_LineCrossSize.push_back(0.0f);
        const int32 lineFirst = m_LineFirstItem[static_cast<size_t>(line)];
        const int32 lineCount = m_LineItemCount[static_cast<size_t>(line)];
        for (int32 i = lineFirst; i < lineFirst + lineCount; ++i) {
            m_Items[static_cast<size_t>(i)].line = line;
        }
    }
}

// ────────────────────────────────────────────────────────────
// 阶段 2：Arrange
// ────────────────────────────────────────────────────────────

bool UIFlex::Arrange(float originX, float originY) {
    if (!m_Measured) return false;
    if (!m_ArrangeDirty) return false;

    const float mainAvailable = MainAvailable(m_LastAvailableWidth, m_LastAvailableHeight);
    float crossCursor = 0.0f;

    for (int32 line = 0; line < m_LineCount; ++line) {
        const int32 first = m_LineFirstItem[static_cast<size_t>(line)];
        const int32 count = m_LineItemCount[static_cast<size_t>(line)];
        const float lineMain = m_LineMainSize[static_cast<size_t>(line)];
        const float lineCross = m_LineCrossSize[static_cast<size_t>(line)];

        const float slack = (mainAvailable > lineMain) ? (mainAvailable - lineMain) : 0.0f;

        float mainCursor = 0.0f;
        float extraGap = 0.0f;
        switch (m_Definition.justify) {
            case UIFlexJustify::Center:
                mainCursor = slack * 0.5f;
                break;
            case UIFlexJustify::End:
                mainCursor = slack;
                break;
            case UIFlexJustify::SpaceBetween:
                extraGap = (count > 1) ? (slack / static_cast<float>(count - 1)) : 0.0f;
                break;
            case UIFlexJustify::SpaceAround:
                extraGap = (count > 0) ? (slack / static_cast<float>(count)) : 0.0f;
                mainCursor = extraGap * 0.5f;
                break;
            case UIFlexJustify::SpaceEvenly:
                extraGap = slack / static_cast<float>(count + 1);
                mainCursor = extraGap;
                break;
            case UIFlexJustify::Start:
            default:
                mainCursor = 0.0f;
                break;
        }

        for (int32 i = first; i < first + count; ++i) {
            Item& item = m_Items[static_cast<size_t>(i)];

            float crossOffset = 0.0f;
            switch (m_Definition.align) {
                case UIFlexAlign::Center: crossOffset = (lineCross - item.crossSize) * 0.5f; break;
                case UIFlexAlign::End:    crossOffset = lineCross - item.crossSize; break;
                case UIFlexAlign::Stretch:
                case UIFlexAlign::Start:
                default: crossOffset = 0.0f; break;
            }
            if (crossOffset < 0.0f) crossOffset = 0.0f;

            if (m_Definition.direction == UIFlexDirection::Row) {
                item.bounds = UIBounds{originX + mainCursor, originY + crossCursor + crossOffset,
                                       item.mainSize, item.crossSize};
            } else {
                item.bounds = UIBounds{originX + crossCursor + crossOffset, originY + mainCursor,
                                       item.crossSize, item.mainSize};
            }
            item.arranged = true;

            const bool hasNext = (i + 1 < first + count);
            mainCursor += item.mainSize + (hasNext ? (m_Definition.mainGap + extraGap) : 0.0f);
        }

        crossCursor += lineCross;
        if (line + 1 < m_LineCount) crossCursor += m_Definition.crossGap;
    }

    m_ArrangeDirty = false;
    ++m_ArrangePassCount;
    return true;
}

UIBounds UIFlex::GetItemBounds(int32 index) const {
    if (index < 0 || index >= GetItemCount()) return UIBounds{};
    return m_Items[static_cast<size_t>(index)].bounds;
}

bool UIFlex::IsItemArranged(int32 index) const {
    if (index < 0 || index >= GetItemCount()) return false;
    return m_Items[static_cast<size_t>(index)].arranged;
}

} // namespace UI
} // namespace Engine

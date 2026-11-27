#include "Engine/UI/Layout/UIGrid.h"

#include <algorithm>

namespace Engine {
namespace UI {

UIGrid::Definition MakeGridDefinition(std::vector<UIGridTrack> columns,
                                      std::vector<UIGridTrack> rows,
                                      float columnGap,
                                      float rowGap) {
    UIGrid::Definition definition;
    definition.columns = std::move(columns);
    definition.rows = std::move(rows);
    definition.columnGap = columnGap;
    definition.rowGap = rowGap;
    return definition;
}

// ────────────────────────────────────────────────────────────
// 定义 / 子项
// ────────────────────────────────────────────────────────────

void UIGrid::SetDefinition(const Definition& definition) {
    m_Definition = definition;
    MarkMeasureDirty();
}

int32 UIGrid::AddItem(const UIGridPlacement& placement, float contentWidth, float contentHeight) {
    Item item;
    item.placement = placement;
    item.placement.rowSpan = ClampSpan(placement.rowSpan);
    item.placement.columnSpan = ClampSpan(placement.columnSpan);
    // 负数（未测量）按 0 处理，避免脏数据渗透到轨道尺寸
    item.contentWidth = (contentWidth > 0.0f) ? contentWidth : 0.0f;
    item.contentHeight = (contentHeight > 0.0f) ? contentHeight : 0.0f;

    m_Items.push_back(item);
    MarkMeasureDirty();
    return static_cast<int32>(m_Items.size()) - 1;
}

void UIGrid::SetItemContentSize(int32 index, float contentWidth, float contentHeight) {
    if (index < 0 || index >= GetItemCount()) return;
    const float w = (contentWidth > 0.0f) ? contentWidth : 0.0f;
    const float h = (contentHeight > 0.0f) ? contentHeight : 0.0f;
    Item& item = m_Items[static_cast<size_t>(index)];
    if (item.contentWidth == w && item.contentHeight == h) return; // 无实质变化不弄脏
    item.contentWidth = w;
    item.contentHeight = h;
    MarkMeasureDirty();
}

void UIGrid::ClearItems() {
    if (m_Items.empty()) return;
    m_Items.clear();
    MarkMeasureDirty();
}

// ────────────────────────────────────────────────────────────
// 脏标记
// ────────────────────────────────────────────────────────────

void UIGrid::MarkMeasureDirty() {
    m_MeasureDirty = true;
    m_ArrangeDirty = true;
}

void UIGrid::MarkArrangeDirty() {
    m_ArrangeDirty = true;
}

// ────────────────────────────────────────────────────────────
// 跨轨辅助
// ────────────────────────────────────────────────────────────

int32 UIGrid::ClampSpanToTracks(int32 first, int32 span, int32 trackCount) const {
    if (trackCount <= 0) return 0;
    if (first < 0) first = 0;
    if (first >= trackCount) return 0; // 起点越界：该项不参与布局
    int32 effective = ClampSpan(span);
    if (first + effective > trackCount) effective = trackCount - first;
    return effective;
}

int32 UIGrid::EffectiveColumnSpan(const Item& item) const {
    return ClampSpanToTracks(item.placement.column, item.placement.columnSpan,
                             static_cast<int32>(m_Definition.columns.size()));
}

int32 UIGrid::EffectiveRowSpan(const Item& item) const {
    return ClampSpanToTracks(item.placement.row, item.placement.rowSpan,
                             static_cast<int32>(m_Definition.rows.size()));
}

// ────────────────────────────────────────────────────────────
// 阶段 1：Measure（解析轨道）
// ────────────────────────────────────────────────────────────

bool UIGrid::Measure(float availableWidth, float availableHeight) {
    const float availableW = (availableWidth > 0.0f) ? availableWidth : 0.0f;
    const float availableH = (availableHeight > 0.0f) ? availableHeight : 0.0f;

    if (!m_MeasureDirty && m_Measured &&
        m_LastAvailableWidth == availableW && m_LastAvailableHeight == availableH) {
        return false; // 复用上一轮解析结果（未变化）
    }

    ResolveTracks(availableW, availableH);

    m_LastAvailableWidth = availableW;
    m_LastAvailableHeight = availableH;
    m_Measured = true;
    m_MeasureDirty = false;
    m_ArrangeDirty = true;
    ++m_MeasurePassCount;
    return true;
}

void UIGrid::ResolveTracks(float availableWidth, float availableHeight) {
    const int32 columnCount = static_cast<int32>(m_Definition.columns.size());
    const int32 rowCount = static_cast<int32>(m_Definition.rows.size());

    m_ColumnSizes.assign(static_cast<size_t>(columnCount), 0.0f);
    m_RowSizes.assign(static_cast<size_t>(rowCount), 0.0f);
    m_ColumnOffsets.assign(static_cast<size_t>(columnCount), 0.0f);
    m_RowOffsets.assign(static_cast<size_t>(rowCount), 0.0f);

    const float columnGaps = m_Definition.columnGap * static_cast<float>(columnCount > 0 ? columnCount - 1 : 0);
    const float rowGaps = m_Definition.rowGap * static_cast<float>(rowCount > 0 ? rowCount - 1 : 0);

    // ── 1) Auto 轨道：取"该轨内、且未跨轨"子项的最大期望尺寸 ──
    // 说明：跨轨子项的期望尺寸不能直接归到某一轨（会造成重复放大），因此
    //       保守地不参与 Auto 计算；调用方若需要可按 Fixed/Fraction 指定。
    float autoColumnsWidth = 0.0f;
    for (const Item& item : m_Items) {
        if (item.placement.column < 0 || item.placement.column >= columnCount) continue;
        if (ClampSpan(item.placement.columnSpan) != 1) continue;
        const UIGridTrack& track = m_Definition.columns[static_cast<size_t>(item.placement.column)];
        if (track.kind != UIGridTrackKind::Auto) continue;
        float& size = m_ColumnSizes[static_cast<size_t>(item.placement.column)];
        size = (item.contentWidth > size) ? item.contentWidth : size;
    }
    for (int32 c = 0; c < columnCount; ++c) {
        if (m_Definition.columns[static_cast<size_t>(c)].kind == UIGridTrackKind::Auto) {
            autoColumnsWidth += m_ColumnSizes[static_cast<size_t>(c)];
        }
    }

    float autoRowsHeight = 0.0f;
    for (const Item& item : m_Items) {
        if (item.placement.row < 0 || item.placement.row >= rowCount) continue;
        if (ClampSpan(item.placement.rowSpan) != 1) continue;
        const UIGridTrack& track = m_Definition.rows[static_cast<size_t>(item.placement.row)];
        if (track.kind != UIGridTrackKind::Auto) continue;
        float& size = m_RowSizes[static_cast<size_t>(item.placement.row)];
        size = (item.contentHeight > size) ? item.contentHeight : size;
    }
    for (int32 r = 0; r < rowCount; ++r) {
        if (m_Definition.rows[static_cast<size_t>(r)].kind == UIGridTrackKind::Auto) {
            autoRowsHeight += m_RowSizes[static_cast<size_t>(r)];
        }
    }

    // ── 2) Fixed 轨道 ──
    float fixedColumnsWidth = 0.0f;
    for (int32 c = 0; c < columnCount; ++c) {
        const UIGridTrack& track = m_Definition.columns[static_cast<size_t>(c)];
        if (track.kind != UIGridTrackKind::Fixed) continue;
        float& size = m_ColumnSizes[static_cast<size_t>(c)];
        size = (track.value > 0.0f) ? track.value : 0.0f;
        fixedColumnsWidth += size;
    }

    float fixedRowsHeight = 0.0f;
    for (int32 r = 0; r < rowCount; ++r) {
        const UIGridTrack& track = m_Definition.rows[static_cast<size_t>(r)];
        if (track.kind != UIGridTrackKind::Fixed) continue;
        float& size = m_RowSizes[static_cast<size_t>(r)];
        size = (track.value > 0.0f) ? track.value : 0.0f;
        fixedRowsHeight += size;
    }

    // ── 3) Fraction 轨道：分配剩余空间（无剩余则保持 0） ──
    float totalWeight = 0.0f;
    int32 fractionCount = 0;
    for (int32 c = 0; c < columnCount; ++c) {
        const UIGridTrack& track = m_Definition.columns[static_cast<size_t>(c)];
        if (track.kind != UIGridTrackKind::Fraction) continue;
        totalWeight += track.Weight();
        ++fractionCount;
    }
    if (fractionCount > 0) {
        const float used = fixedColumnsWidth + autoColumnsWidth + columnGaps;
        const float remaining = availableWidth - used;
        if (remaining > 0.0f) {
            // 权重归一后分配；最后一轨吃掉浮点余量，保证总和精确等于 remaining。
            float consumed = 0.0f;
            int32 applied = 0;
            int32 lastFraction = -1;
            for (int32 c = 0; c < columnCount; ++c) {
                if (m_Definition.columns[static_cast<size_t>(c)].kind == UIGridTrackKind::Fraction) {
                    lastFraction = c;
                }
            }
            for (int32 c = 0; c < columnCount; ++c) {
                const UIGridTrack& track = m_Definition.columns[static_cast<size_t>(c)];
                if (track.kind != UIGridTrackKind::Fraction) continue;
                float size = (c == lastFraction)
                                 ? (remaining - consumed)
                                 : (remaining * (track.Weight() / totalWeight));
                if (size < 0.0f) size = 0.0f;
                m_ColumnSizes[static_cast<size_t>(c)] = size;
                consumed += size;
                ++applied;
            }
            (void)applied;
        }
    }

    float totalWeightRows = 0.0f;
    int32 fractionRowCount = 0;
    for (int32 r = 0; r < rowCount; ++r) {
        const UIGridTrack& track = m_Definition.rows[static_cast<size_t>(r)];
        if (track.kind != UIGridTrackKind::Fraction) continue;
        totalWeightRows += track.Weight();
        ++fractionRowCount;
    }
    if (fractionRowCount > 0) {
        const float used = fixedRowsHeight + autoRowsHeight + rowGaps;
        const float remaining = availableHeight - used;
        if (remaining > 0.0f) {
            float consumed = 0.0f;
            int32 lastFraction = -1;
            for (int32 r = 0; r < rowCount; ++r) {
                if (m_Definition.rows[static_cast<size_t>(r)].kind == UIGridTrackKind::Fraction) {
                    lastFraction = r;
                }
            }
            for (int32 r = 0; r < rowCount; ++r) {
                const UIGridTrack& track = m_Definition.rows[static_cast<size_t>(r)];
                if (track.kind != UIGridTrackKind::Fraction) continue;
                float size = (r == lastFraction)
                                 ? (remaining - consumed)
                                 : (remaining * (track.Weight() / totalWeightRows));
                if (size < 0.0f) size = 0.0f;
                m_RowSizes[static_cast<size_t>(r)] = size;
                consumed += size;
            }
        }
    }

    // ── 4) 轨道原点（相对网格内容左上角） ──
    float cursor = 0.0f;
    for (int32 c = 0; c < columnCount; ++c) {
        m_ColumnOffsets[static_cast<size_t>(c)] = cursor;
        cursor += m_ColumnSizes[static_cast<size_t>(c)];
        if (c + 1 < columnCount) cursor += m_Definition.columnGap;
    }
    cursor = 0.0f;
    for (int32 r = 0; r < rowCount; ++r) {
        m_RowOffsets[static_cast<size_t>(r)] = cursor;
        cursor += m_RowSizes[static_cast<size_t>(r)];
        if (r + 1 < rowCount) cursor += m_Definition.rowGap;
    }

    // 内容尺寸 = 最后一轨末端（含轨间 gap）。cursor 此时是行方向末端。
    float contentWidth = 0.0f;
    for (int32 c = 0; c < columnCount; ++c) {
        contentWidth = m_ColumnOffsets[static_cast<size_t>(c)] + m_ColumnSizes[static_cast<size_t>(c)];
    }
    m_ContentBounds = UIBounds{0.0f, 0.0f, contentWidth, cursor};
}

// ────────────────────────────────────────────────────────────
// 阶段 2：Arrange
// ────────────────────────────────────────────────────────────

bool UIGrid::Arrange(float originX, float originY) {
    if (!m_Measured) return false;      // 未 Measure 不允许 Arrange
    if (!m_ArrangeDirty) return false;  // 没有新变化：复用既有 bounds

    const int32 columnCount = static_cast<int32>(m_ColumnSizes.size());

    for (Item& item : m_Items) {
        const int32 columnSpan = EffectiveColumnSpan(item);
        const int32 rowSpan = EffectiveRowSpan(item);

        item.arranged = false;
        if (columnSpan <= 0 || rowSpan <= 0) {
            item.bounds = UIBounds{originX, originY, 0.0f, 0.0f};
            continue;
        }

        const int32 firstColumn = item.placement.column;
        const int32 firstRow = item.placement.row;
        const float x = originX + m_ColumnOffsets[static_cast<size_t>(firstColumn)];
        const float y = originY + m_RowOffsets[static_cast<size_t>(firstRow)];

        const int32 lastColumn = firstColumn + columnSpan - 1;
        const int32 lastRow = firstRow + rowSpan - 1;

        const float width = (m_ColumnOffsets[static_cast<size_t>(lastColumn)] +
                             m_ColumnSizes[static_cast<size_t>(lastColumn)]) -
                            m_ColumnOffsets[static_cast<size_t>(firstColumn)];
        const float height = (m_RowOffsets[static_cast<size_t>(lastRow)] +
                              m_RowSizes[static_cast<size_t>(lastRow)]) -
                             m_RowOffsets[static_cast<size_t>(firstRow)];

        item.bounds = UIBounds{x, y, (width > 0.0f) ? width : 0.0f,
                               (height > 0.0f) ? height : 0.0f};
        item.arranged = true;
    }

    m_ArrangeDirty = false;
    ++m_ArrangePassCount;
    (void)columnCount;
    return true;
}

// ────────────────────────────────────────────────────────────
// 查询
// ────────────────────────────────────────────────────────────

UIBounds UIGrid::GetItemBounds(int32 index) const {
    if (index < 0 || index >= GetItemCount()) return UIBounds{};
    return At(index).bounds;
}

bool UIGrid::IsItemArranged(int32 index) const {
    if (index < 0 || index >= GetItemCount()) return false;
    return At(index).arranged;
}

} // namespace UI
} // namespace Engine

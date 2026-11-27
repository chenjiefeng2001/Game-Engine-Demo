#pragma once

/**
 * @file UIGrid.h
 * @brief 运行时 Grid 布局（栈 B：原生引擎 UI 布局内核）
 *
 * 设计要点（UI-LAYOUT-1）：
 *   - 轨道（column / row）三种尺寸语义：Fixed(像素) / Auto(内容) / Fraction(权重余量)
 *   - 子项可跨轨（columnSpan / rowSpan），跨轨尺寸 = 各轨之和 + 轨间 gap
 *   - 两阶段布局：Measure（解析轨道 + 缓存期望尺寸）→ Arrange（写回最终 bounds）
 *   - 脏标记：结构（增删项/改定义）→ measure dirty；内容尺寸变化 → measure dirty；
 *             仅原点变化时只需 arrange dirty，Measure 结果被复用（布局 pass 可计数）
 *   - DPI / SafeArea 走 UILayoutEnvironment，全部输入为逻辑像素，输出为物理像素
 *
 * 该内核无任何图形 API 依赖：可被引擎内 UI、bridge 与单元测试复用。
 */

#include "Engine/UI/Layout/UILayoutTypes.h"   // UIBounds / UIThickness / UILayoutEnvironment
#include <vector>

namespace Engine {
namespace UI {
// ────────────────────────────────────────────────────────────
// 轨道定义
// ────────────────────────────────────────────────────────────

enum class UIGridTrackKind : uint8 {
    Fixed = 0,    ///< value 即逻辑像素宽度/高度
    Auto = 1,     ///< 由该轨内（未跨轨）子项的期望尺寸决定
    Fraction = 2, ///< 分配剩余空间，value 为权重（<=0 视为 1）
};

struct UIGridTrack {
    UIGridTrackKind kind = UIGridTrackKind::Auto;
    float value = 0.0f;

    static UIGridTrack Fixed(float pixels) { return UIGridTrack{UIGridTrackKind::Fixed, pixels}; }
    static UIGridTrack Auto() { return UIGridTrack{UIGridTrackKind::Auto, 0.0f}; }
    static UIGridTrack Fraction(float weight = 1.0f) {
        return UIGridTrack{UIGridTrackKind::Fraction, weight};
    }

    float Weight() const { return value > 0.0f ? value : 1.0f; }
};

// ────────────────────────────────────────────────────────────
// 子项摆放
// ────────────────────────────────────────────────────────────

struct UIGridPlacement {
    int32 row = 0;
    int32 column = 0;
    /// >= 1；0 或负数被规范化为 1（"跨 1 轨" == 不跨轨）
    int32 rowSpan = 1;
    int32 columnSpan = 1;
};

class UIGrid {
public:
    struct Definition {
        std::vector<UIGridTrack> columns;
        std::vector<UIGridTrack> rows;
        float columnGap = 0.0f;
        float rowGap = 0.0f;
    };

    struct ItemBounds {
        UIBounds bounds;
        int32 index = -1;
    };

    UIGrid() = default;

    // ── 定义 ──

    /// 替换轨道定义（结构变化 → 需要重新 Measure）
    void SetDefinition(const Definition& definition);
    const Definition& GetDefinition() const { return m_Definition; }

    // ── 子项 ──

    /// 追加子项；返回其索引。contentWidth/Height 为逻辑像素期望尺寸（Measure 输入）。
    int32 AddItem(const UIGridPlacement& placement, float contentWidth, float contentHeight);

    /// 更新子项期望尺寸（内容变化 → Measure dirty，但 Arrange 需要重新执行）
    void SetItemContentSize(int32 index, float contentWidth, float contentHeight);

    /// 移除所有子项（结构变化）
    void ClearItems();

    int32 GetItemCount() const { return static_cast<int32>(m_Items.size()); }
    const UIGridPlacement& GetItemPlacement(int32 index) const { return At(index).placement; }

    // ── 脏标记（UI-LAYOUT-1） ──

    /// 结构或约束变化：Measure 与 Arrange 都必须重跑
    void MarkMeasureDirty();
    /// 仅原点变化：复用已解析轨道，只重算 bounds
    void MarkArrangeDirty();

    bool IsMeasureDirty() const { return m_MeasureDirty; }
    bool IsArrangeDirty() const { return m_ArrangeDirty; }

    /// Measure 实际解析轨道的次数（测试用于证明脏标记确实短路了重复计算）
    uint32 GetMeasurePassCount() const { return m_MeasurePassCount; }
    /// Arrange 实际重算 bounds 的次数
    uint32 GetArrangePassCount() const { return m_ArrangePassCount; }

    // ── 两阶段布局 ──

    /// 阶段 1：解析列/行尺寸并缓存。available 为逻辑像素可用空间。
    /// 已有可用结果且未标脏时直接复用（返回 false 表示未重算）。
    bool Measure(float availableWidth, float availableHeight);

    /// 阶段 2：把子项写入最终 bounds。调用 Arrange 前必须已 Measure。
    bool Arrange(float originX, float originY);

    // ── 查询 ──

    /// Measure 后的内容总尺寸（轨道和 + gap）
    const UIBounds& GetContentBounds() const { return m_ContentBounds; }

    int32 GetResolvedColumnCount() const { return static_cast<int32>(m_ColumnSizes.size()); }
    int32 GetResolvedRowCount() const { return static_cast<int32>(m_RowSizes.size()); }

    float GetColumnSize(int32 index) const { return AtSize(m_ColumnSizes, index); }
    float GetRowSize(int32 index) const { return AtSize(m_RowSizes, index); }

    /// 已 Arrange 的子项 bounds；未摆放时返回空矩形。
    UIBounds GetItemBounds(int32 index) const;

    /// 子项是否已成功摆放（越界/被裁剪的项返回 false）
    bool IsItemArranged(int32 index) const;

private:
    struct Item {
        UIGridPlacement placement;
        float contentWidth = 0.0f;
        float contentHeight = 0.0f;
        UIBounds bounds;
        bool arranged = false;
    };

    static int32 ClampSpan(int32 span) { return span > 0 ? span : 1; }
    static float AtSize(const std::vector<float>& sizes, int32 index) {
        if (index < 0 || index >= static_cast<int32>(sizes.size())) return 0.0f;
        return sizes[static_cast<size_t>(index)];
    }
    const Item& At(int32 index) const {
        return m_Items[static_cast<size_t>(index)];
    }

    void ResolveTracks(float availableWidth, float availableHeight);
    int32 EffectiveColumnSpan(const Item& item) const;
    int32 EffectiveRowSpan(const Item& item) const;
    /// 子项跨越的轨道区间 [first, first+span)，越界时收缩到轨道数内
    int32 ClampSpanToTracks(int32 first, int32 span, int32 trackCount) const;

    Definition m_Definition;

    std::vector<Item> m_Items;

    // 解析后的轨道尺寸 + 原点（逻辑像素）
    std::vector<float> m_ColumnSizes;
    std::vector<float> m_RowSizes;
    std::vector<float> m_ColumnOffsets;
    std::vector<float> m_RowOffsets;

    UIBounds m_ContentBounds;

    bool m_MeasureDirty = true;
    bool m_ArrangeDirty = true;
    bool m_Measured = false;

    // 上次 Measure 的可用空间：尺寸变化同样使轨道解析失效。
    float m_LastAvailableWidth = -1.0f;
    float m_LastAvailableHeight = -1.0f;

    uint32 m_MeasurePassCount = 0;
    uint32 m_ArrangePassCount = 0;
};

// ────────────────────────────────────────────────────────────
// 便捷构造（测试与调用方共用，避免手写向量重复）
// ────────────────────────────────────────────────────────────

/// columns: 形如 {Fixed(200), Auto(), Fraction(2)} 的轨道列表 + 统一 gap
UIGrid::Definition MakeGridDefinition(std::vector<UIGridTrack> columns,
                                      std::vector<UIGridTrack> rows,
                                      float columnGap = 0.0f,
                                      float rowGap = 0.0f);

} // namespace UI
} // namespace Engine

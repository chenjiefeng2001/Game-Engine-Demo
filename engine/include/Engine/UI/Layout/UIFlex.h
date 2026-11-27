#pragma once

/**
 * @file UIFlex.h
 * @brief 运行时 Flex 布局（栈 B：一路布局内核，UI-LAYOUT-1）
 *
 * 语义对齐 CSS flexbox 的最小可用子集 + Avalonia StackPanel 的常见用法：
 *   - direction: Row / Column
 *   - 子项 grow（权重余量分配）/ shrink（空间不足时按 basis 收缩）
 *   - basis：Fixed(逻辑像素) 或 Auto(内容期望尺寸)
 *   - justify：Start / Center / End / SpaceBetween / SpaceAround / SpaceEvenly
 *   - align：Start / Center / End / Stretch（交叉轴）
 *   - wrap：NoWrap / Wrap（按行/列换行，行距 = crossGap）
 *   - gap：主轴 gap + 交叉轴 gap
 *
 * 与 UIGrid 相同的两条约定：
 *   1. 两阶段布局：Measure（算主轴分配）→ Arrange（写回 bounds）；
 *   2. 全部输入为逻辑像素，物理像素由调用方通过 UILayoutEnvironment 转换。
 *
 * 该内核无任何图形 API 依赖。
 */

#include "Engine/UI/Layout/UILayoutTypes.h"
#include <vector>

namespace Engine {
namespace UI {

enum class UIFlexDirection : uint8 {
    Row = 0,
    Column = 1,
};

enum class UIFlexJustify : uint8 {
    Start = 0,
    Center = 1,
    End = 2,
    SpaceBetween = 3,
    SpaceAround = 4,
    SpaceEvenly = 5,
};

enum class UIFlexAlign : uint8 {
    Start = 0,
    Center = 1,
    End = 2,
    Stretch = 3,
};

enum class UIFlexWrap : uint8 {
    NoWrap = 0,
    Wrap = 1,
};

/// 主轴尺寸来源
enum class UIFlexBasis : uint8 {
    Auto = 0,   ///< 用内容期望尺寸
    Fixed = 1,  ///< 用 value 逻辑像素
    /// 用可用空间的固定比例（value 为 0..1）
    Percent = 2,
};

struct UIFlexItemSpec {
    UIFlexBasis basis = UIFlexBasis::Auto;
    float basisValue = 0.0f;
    /// >0 参与剩余空间分配；0 = 不 grow
    float grow = 0.0f;
    /// >0 空间不足时参与收缩（按 basis 加权）
    float shrink = 1.0f;
    /// 主轴方向最小尺寸（逻辑像素）
    float minMain = 0.0f;
    /// 主轴方向最大尺寸（<=0 表示不限制）
    float maxMain = 0.0f;

    static UIFlexItemSpec Auto() { return UIFlexItemSpec{}; }
    static UIFlexItemSpec Fixed(float pixels) {
        UIFlexItemSpec s;
        s.basis = UIFlexBasis::Fixed;
        s.basisValue = pixels;
        return s;
    }
    static UIFlexItemSpec Grow(float weight = 1.0f) {
        UIFlexItemSpec s;
        s.grow = weight > 0.0f ? weight : 1.0f;
        return s;
    }
};

class UIFlex {
public:
    struct Definition {
        UIFlexDirection direction = UIFlexDirection::Row;
        UIFlexJustify justify = UIFlexJustify::Start;
        UIFlexAlign align = UIFlexAlign::Stretch;
        UIFlexWrap wrap = UIFlexWrap::NoWrap;
        /// 主轴子项间距（逻辑像素）
        float mainGap = 0.0f;
        /// 交叉轴换行间距（逻辑像素）
        float crossGap = 0.0f;
    };

    UIFlex() = default;

    void SetDefinition(const Definition& definition);
    const Definition& GetDefinition() const { return m_Definition; }

    /// contentWidth/Height 为该子项的内容期望尺寸（逻辑像素）
    int32 AddItem(const UIFlexItemSpec& spec, float contentWidth, float contentHeight);
    void SetItemContentSize(int32 index, float contentWidth, float contentHeight);
    void ClearItems();

    int32 GetItemCount() const { return static_cast<int32>(m_Items.size()); }

    // ── 脏标记 ──
    void MarkMeasureDirty();
    void MarkArrangeDirty();
    bool IsMeasureDirty() const { return m_MeasureDirty; }
    bool IsArrangeDirty() const { return m_ArrangeDirty; }

    uint32 GetMeasurePassCount() const { return m_MeasurePassCount; }
    uint32 GetArrangePassCount() const { return m_ArrangePassCount; }

    // ── 两阶段 ──
    /// 解析主轴分配；未变化且可用空间相同时返回 false（复用）。
    bool Measure(float availableWidth, float availableHeight);
    /// 把结果写回子项 bounds。
    bool Arrange(float originX, float originY);

    // ── 查询 ──
    const UIBounds& GetContentBounds() const { return m_ContentBounds; }
    UIBounds GetItemBounds(int32 index) const;
    bool IsItemArranged(int32 index) const;
    /// 换行后的行（列方向时是"列带"）数量；NoWrap 恒为 1（有子项时）
    int32 GetLineCount() const { return m_LineCount; }

private:
    struct Item {
        UIFlexItemSpec spec;
        float contentWidth = 0.0f;
        float contentHeight = 0.0f;
        UIBounds bounds;
        bool arranged = false;
        // Measure 结果（主轴长度 + 交叉轴长度，逻辑像素）
        float mainSize = 0.0f;
        float crossSize = 0.0f;
        int32 line = 0;
    };

    static int32 ClampIndex(int32 index, int32 count) { return (index >= 0 && index < count) ? index : -1; }
    float MainOf(float w, float h) const { return m_Definition.direction == UIFlexDirection::Row ? w : h; }
    float CrossOf(float w, float h) const { return m_Definition.direction == UIFlexDirection::Row ? h : w; }
    float MainAvailable(float w, float h) const { return MainOf(w, h); }
    float CrossAvailable(float w, float h) const { return CrossOf(w, h); }

    /// 按 wrap 预分行，并缓存每行主轴和 / 交叉轴最大值
    void BuildLines(float mainAvailable);

    Definition m_Definition;
    std::vector<Item> m_Items;

    int32 m_LineCount = 0;
    std::vector<int32> m_LineFirstItem;   ///< 每行起始子项索引
    std::vector<int32> m_LineItemCount;   ///< 每行子项数
    std::vector<float> m_LineMainSize;    ///< 每行主轴总占用（含 gap）
    std::vector<float> m_LineCrossSize;   ///< 每行交叉轴高度（最高子项）

    UIBounds m_ContentBounds;

    bool m_MeasureDirty = true;
    bool m_ArrangeDirty = true;
    bool m_Measured = false;
    float m_LastAvailableWidth = -1.0f;
    float m_LastAvailableHeight = -1.0f;

    uint32 m_MeasurePassCount = 0;
    uint32 m_ArrangePassCount = 0;
};

/// 便捷构造（测试与调用方共用）
UIFlex::Definition MakeFlexDefinition(UIFlexDirection direction,
                                      UIFlexJustify justify = UIFlexJustify::Start,
                                      UIFlexAlign align = UIFlexAlign::Stretch,
                                      float mainGap = 0.0f);

} // namespace UI
} // namespace Engine

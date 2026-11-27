#pragma once

/**
 * @file UIControl.h
 * @brief 运行时控件树 + 两阶段布局调度（栈 B：UI-LAYOUT-1）
 *
 * 定位：把 UIGrid / UIFlex / UIAnchor 三个布局内核挂成一棵**保留模式控件树**，
 * 由树统一调度 Measure → Arrange，并负责脏标记向上冒泡。
 *
 * 与 ImGui 的即时模式不同，这里是显式树（编辑器面板/视口叠层/游戏 HUD 需要
 * 稳定的节点标识与可复用的布局结果）。但**不做**样式、绘制与输入：
 * 该层只产出每个节点的最终 bounds（逻辑像素），渲染由调用方决定。
 *
 * 脏传播规则（UI-LAYOUT-1）：
 *   - 节点内容/布局参数变化 → MarkMeasureDirty() → 自己与所有祖先 measure dirty
 *   - 只移动（origin 变化）→ MarkArrangeDirty() → 自己与所有祖先 arrange dirty
 *   - Layout() 自顶向下：measure dirty 的子树跑 Measure；arrange dirty 的子树跑 Arrange
 *   - 计数 GetMeasurePassCount/GetArrangePassCount 供性能测试断言
 *
 * DPI：树的 bounds 全部是逻辑像素。UILayoutEnvironment 只在 Root 处提供
 * 窗口逻辑尺寸（物理尺寸 / dpiScale）；叶子节点不需要知道 DPI。
 */

#include "Engine/UI/Layout/UIGrid.h"
#include "Engine/UI/Layout/UIFlex.h"
#include "Engine/UI/Layout/UIAnchor.h"

#include <memory>
#include <string>
#include <vector>

namespace Engine {
namespace UI {

enum class UIControlLayout : uint8 {
    None = 0,   ///< 叶子：尺寸由 SetPreferredSize 或父容器决定
    Grid = 1,
    Flex = 2,
    Anchor = 3,
};

/// 对齐方式（父容器给子项多余空间时如何摆放）
enum class UIControlAlign : uint8 {
    Start = 0,
    Center = 1,
    End = 2,
    Stretch = 3,
};

struct UIControlStyle {
    /// 四边 margin（逻辑像素，布局外距）
    UIThickness margin;
    /// 四边 padding（逻辑像素，内容内距）
    UIThickness padding;
    UIControlAlign horizontalAlign = UIControlAlign::Stretch;
    UIControlAlign verticalAlign = UIControlAlign::Stretch;
    /// 跨轨/跨行（Grid 模式）
    int32 row = 0;
    int32 column = 0;
    int32 rowSpan = 1;
    int32 columnSpan = 1;
    /// Flex 模式下的子项规格
    UIFlexItemSpec flex;
    /// Anchor 模式下的锚点
    UIAnchorSpec anchor = UIAnchorSpec::TopLeft(0, 0, 0, 0);
};

class UIControl {
public:
    explicit UIControl(std::string id = {});
    ~UIControl();

    UIControl(const UIControl&) = delete;
    UIControl& operator=(const UIControl&) = delete;

    // ── 标识 ──
    const std::string& GetId() const { return m_Id; }
    void SetId(std::string id) { m_Id = std::move(id); }

    // ── 树结构 ──
    /// 追加子节点（转移所有权）；返回裸指针便于链式配置
    UIControl* AddChild(std::unique_ptr<UIControl> child);
    UIControl* AddChild(std::string id);
    bool RemoveChild(const UIControl* child);
    void ClearChildren();

    UIControl* GetParent() const { return m_Parent; }
    const std::vector<std::unique_ptr<UIControl>>& GetChildren() const { return m_Children; }
    int32 GetChildCount() const { return static_cast<int32>(m_Children.size()); }
    UIControl* GetChild(int32 index);

    /// 按 id 深度优先查找（调试/测试用，不要每帧调用）
    UIControl* Find(const std::string& id);

    // ── 布局配置 ──
    void SetLayout(UIControlLayout layout);
    UIControlLayout GetLayout() const { return m_Layout; }

    void SetStyle(const UIControlStyle& style);
    const UIControlStyle& GetStyle() const { return m_Style; }

    void SetVisible(bool visible);
    bool IsVisible() const { return m_Visible; }

    /// 叶子/固定尺寸（逻辑像素）。Stretch 对齐时被父容器覆盖。
    void SetPreferredSize(float width, float height);
    float GetPreferredWidth() const { return m_PreferredWidth; }
    float GetPreferredHeight() const { return m_PreferredHeight; }

    /// Grid 定义（仅 Layout == Grid 生效）
    void SetGridDefinition(const UIGrid::Definition& definition);
    const UIGrid::Definition& GetGridDefinition() const { return m_GridDefinition; }

    /// Flex 定义（仅 Layout == Flex 生效）
    void SetFlexDefinition(const UIFlex::Definition& definition);
    const UIFlex::Definition& GetFlexDefinition() const { return m_FlexDefinition; }

    /// 锚点模式（仅 Layout == Anchor 生效，作用于本节点的子项）
    void SetAnchorMode(UIAnchorMode mode);

    // ── 脏标记 ──
    void MarkMeasureDirty();
    void MarkArrangeDirty();
    bool IsMeasureDirty() const { return m_MeasureDirty; }
    bool IsArrangeDirty() const { return m_ArrangeDirty; }

    // ── 两阶段布局（由 Root 调度；也可单独调用子树做测试） ──
    /// 返回本节点的期望尺寸（逻辑像素，含 padding，不含 margin）
    UISize Measure(float availableWidth, float availableHeight);
    /// 在给定 bounds 内摆放自己与子项；返回是否真实执行
    bool Arrange(const UIBounds& bounds);

    // ── 结果 ──
    /// 最终布局框（逻辑像素，含 margin 外的绝对位置）
    const UIBounds& GetBounds() const { return m_Bounds; }
    /// 内容框（bounds 去掉 margin/padding 后给子项使用的区域）
    const UIBounds& GetContentBounds() const { return m_ContentBounds; }

    uint32 GetMeasurePassCount() const { return m_MeasurePassCount; }
    uint32 GetArrangePassCount() const { return m_ArrangePassCount; }

    /// 隐藏节点及其子树：把 bounds 清空（不留"最后已知位置"给命中测试）。
    void CollapseBounds();

    /// 按 id 前缀统计子树节点数（测试用）
    int32 CountNodes() const;

private:
    UISize MeasureSelf(float availableWidth, float availableHeight);
    UISize MeasureChildren(float availableWidth, float availableHeight);
    void ArrangeChildren(const UIBounds& content);

    std::string m_Id;
    UIControl* m_Parent = nullptr;
    std::vector<std::unique_ptr<UIControl>> m_Children;

    UIControlLayout m_Layout = UIControlLayout::None;
    UIControlStyle m_Style;

    UIGrid m_Grid;
    UIFlex m_Flex;
    UIGrid::Definition m_GridDefinition;
    UIFlex::Definition m_FlexDefinition;
    UIAnchorMode m_AnchorMode = UIAnchorMode::TopLeft;

    float m_PreferredWidth = 0.0f;
    float m_PreferredHeight = 0.0f;
    bool m_Visible = true;

    UIBounds m_Bounds;
    UIBounds m_ContentBounds;

    bool m_MeasureDirty = true;
    bool m_ArrangeDirty = true;
    uint32 m_MeasurePassCount = 0;
    uint32 m_ArrangePassCount = 0;
};

/**
 * 控件树根：持有窗口逻辑尺寸 + DPI 环境，统一调度 Measure/Arrange。
 *
 * 典型每帧用法：
 *   root.SetViewport(logicalWidth, logicalHeight, env);
 *   root.Layout();
 */
class UIControlRoot {
public:
    explicit UIControlRoot(std::unique_ptr<UIControl> rootControl = nullptr);

    UIControl* GetRoot() const { return m_Root.get(); }
    void SetRoot(std::unique_ptr<UIControl> rootControl);

    /// 窗口逻辑尺寸（= 物理尺寸 / dpiScale）+ DPI 环境
    void SetViewport(float logicalWidth, float logicalHeight, const UILayoutEnvironment& env);
    float GetViewportWidth() const { return m_ViewportWidth; }
    float GetViewportHeight() const { return m_ViewportHeight; }
    const UILayoutEnvironment& GetEnvironment() const { return m_Environment; }

    /// 应用安全区后的可用逻辑区域
    UIBounds GetSafeContentBounds() const;

    /// 全树布局：根 Measure（若脏）+ 根 Arrange（若脏）
    bool Layout();

    uint32 GetLayoutPassCount() const { return m_LayoutPassCount; }

private:
    std::unique_ptr<UIControl> m_Root;
    float m_ViewportWidth = 0.0f;
    float m_ViewportHeight = 0.0f;
    UILayoutEnvironment m_Environment;
    uint32 m_LayoutPassCount = 0;
};

} // namespace UI
} // namespace Engine

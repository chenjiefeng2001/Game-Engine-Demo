// UI-LAYOUT-1 gate (stack B): UIFlex grow/shrink/justify/align/wrap,
// UIAnchor Fill/Stretch/TopLeft/Center, and UIControl two-phase layout with
// dirty-flag short-circuiting + DPI/SafeArea propagation. Pure CPU.
#include <gtest/gtest.h>

#include "Engine/UI/Layout/UIAnchor.h"
#include "Engine/UI/Layout/UIControl.h"
#include "Engine/UI/Layout/UIFlex.h"

using Engine::UI::UIBounds;
using Engine::UI::UIControl;
using Engine::UI::UIControlAlign;
using Engine::UI::UIControlLayout;
using Engine::UI::UIControlRoot;
using Engine::UI::UIControlStyle;
using Engine::UI::UIFlex;
using Engine::UI::UIFlexAlign;
using Engine::UI::UIFlexDirection;
using Engine::UI::UIFlexJustify;
using Engine::UI::UIFlexItemSpec;
using Engine::UI::UIFlexWrap;
using Engine::UI::UILayoutEnvironment;
using Engine::UI::UIAnchor;
using Engine::UI::UIAnchorSpec;
using Engine::UI::UIThickness;

namespace {

constexpr float kEps = 1e-3f;

void ExpectNear(float actual, float expected, const char* what) {
    EXPECT_NEAR(actual, expected, kEps) << what;
}

// ────────────────────────────────────────────────────────────
// UIFlex
// ────────────────────────────────────────────────────────────

TEST(UIFlexMainAxis, GrowWeightSharesRemainderExactly) {
    UIFlex flex;
    flex.SetDefinition(Engine::UI::MakeFlexDefinition(UIFlexDirection::Row));

    const int32 a = flex.AddItem(UIFlexItemSpec::Fixed(100.0f), 0.0f, 20.0f);
    const int32 b = flex.AddItem(UIFlexItemSpec::Grow(2.0f), 0.0f, 20.0f);
    const int32 c = flex.AddItem(UIFlexItemSpec::Grow(1.0f), 0.0f, 20.0f);

    ASSERT_TRUE(flex.Measure(600.0f, 100.0f));
    ASSERT_TRUE(flex.Arrange(0.0f, 0.0f));

    ExpectNear(flex.GetItemBounds(a).width, 100.0f, "fixed stays fixed");
    ExpectNear(flex.GetItemBounds(b).width, 333.333f, "grow 2/3 of 500");
    ExpectNear(flex.GetItemBounds(c).width, 166.667f, "grow 1/3 of 500");

    // 三者总和必须精确等于可用宽度（最后一根吃掉浮点余量）。
    ExpectNear(flex.GetItemBounds(a).width + flex.GetItemBounds(b).width + flex.GetItemBounds(c).width,
               600.0f, "no float drift");
}

TEST(UIFlexMainAxis, ShrinkReducesOverflowingItemsButRespectsMinMain) {
    UIFlex flex;
    flex.SetDefinition(Engine::UI::MakeFlexDefinition(UIFlexDirection::Row));

    UIFlexItemSpec fixedSpec = UIFlexItemSpec::Fixed(400.0f);
    fixedSpec.minMain = 0.0f;
    UIFlexItemSpec elasticSpec = UIFlexItemSpec::Fixed(400.0f);
    elasticSpec.minMain = 150.0f;

    flex.AddItem(fixedSpec, 0.0f, 10.0f);
    flex.AddItem(elasticSpec, 0.0f, 10.0f);

    ASSERT_TRUE(flex.Measure(500.0f, 100.0f));
    ASSERT_TRUE(flex.Arrange(0.0f, 0.0f));

    // 缺口 300，按 (shrink*main) 等权各让 150：400->250，400->250（>=minMain）。
    ExpectNear(flex.GetItemBounds(0).width, 250.0f, "first shrinks by half the deficit");
    ExpectNear(flex.GetItemBounds(1).width, 250.0f, "second shrinks by half the deficit");
}

TEST(UIFlexMainAxis, MainGapIsChargedBetweenItemsOnly) {
    UIFlex flex;
    UIFlex::Definition def = Engine::UI::MakeFlexDefinition(UIFlexDirection::Column, UIFlexJustify::Start,
                                                            UIFlexAlign::Stretch, 12.0f);
    flex.SetDefinition(def);

    flex.AddItem(UIFlexItemSpec::Fixed(40.0f), 100.0f, 0.0f);
    flex.AddItem(UIFlexItemSpec::Fixed(40.0f), 100.0f, 0.0f);
    flex.AddItem(UIFlexItemSpec::Fixed(40.0f), 100.0f, 0.0f);

    ASSERT_TRUE(flex.Measure(200.0f, 400.0f));
    ASSERT_TRUE(flex.Arrange(0.0f, 0.0f));

    ExpectNear(flex.GetItemBounds(0).y, 0.0f, "first item at origin");
    ExpectNear(flex.GetItemBounds(1).y, 52.0f, "40 + 12 gap");
    ExpectNear(flex.GetItemBounds(2).y, 104.0f, "2 * (40 + 12)");
    ExpectNear(flex.GetContentBounds().height, 144.0f, "3 * 40 + 2 * 12");
}

TEST(UIFlexJustify, CenterAndEndOffsetTheWholeLine) {
    UIFlex flex;
    flex.SetDefinition(Engine::UI::MakeFlexDefinition(UIFlexDirection::Row, UIFlexJustify::Center));
    for (int i = 0; i < 2; ++i) flex.AddItem(UIFlexItemSpec::Fixed(100.0f), 0.0f, 30.0f);

    ASSERT_TRUE(flex.Measure(400.0f, 100.0f));
    ASSERT_TRUE(flex.Arrange(0.0f, 0.0f));
    // 占用 200，余量 200 -> 起点 100
    ExpectNear(flex.GetItemBounds(0).x, 100.0f, "centered start");
    ExpectNear(flex.GetItemBounds(1).x, 200.0f, "centered second");

    flex.SetDefinition(Engine::UI::MakeFlexDefinition(UIFlexDirection::Row, UIFlexJustify::End));
    flex.MarkMeasureDirty();
    ASSERT_TRUE(flex.Measure(400.0f, 100.0f));
    ASSERT_TRUE(flex.Arrange(0.0f, 0.0f));
    ExpectNear(flex.GetItemBounds(0).x, 200.0f, "end-aligned start");
}

TEST(UIFlexJustify, SpaceBetweenPushesFirstToStartAndLastToEnd) {
    UIFlex flex;
    flex.SetDefinition(Engine::UI::MakeFlexDefinition(UIFlexDirection::Row, UIFlexJustify::SpaceBetween));
    for (int i = 0; i < 3; ++i) flex.AddItem(UIFlexItemSpec::Fixed(100.0f), 0.0f, 30.0f);

    ASSERT_TRUE(flex.Measure(500.0f, 100.0f));
    ASSERT_TRUE(flex.Arrange(0.0f, 0.0f));

    ExpectNear(flex.GetItemBounds(0).x, 0.0f, "first at start");
    ExpectNear(flex.GetItemBounds(1).x, 200.0f, "gap 100 distributes evenly");
    ExpectNear(flex.GetItemBounds(2).x, 400.0f, "last flush with the end");
}

TEST(UIFlexAlign, CrossAxisCenterAndStretch) {
    UIFlex flex;
    UIFlex::Definition def = Engine::UI::MakeFlexDefinition(UIFlexDirection::Row, UIFlexJustify::Start,
                                                            UIFlexAlign::Center);
    flex.SetDefinition(def);
    flex.AddItem(UIFlexItemSpec::Fixed(80.0f), 0.0f, 20.0f);
    flex.AddItem(UIFlexItemSpec::Fixed(80.0f), 0.0f, 60.0f);

    // NoWrap 单行的交叉轴 = 容器交叉轴（CSS 语义）；这里传 60 让行高正好等于
    // 最高子项，便于断言"居中只偏移矮项、不动高项"。
    ASSERT_TRUE(flex.Measure(200.0f, 60.0f));
    ASSERT_TRUE(flex.Arrange(0.0f, 0.0f));

    ExpectNear(flex.GetItemBounds(0).y, 20.0f, "center align offsets smaller item");
    ExpectNear(flex.GetItemBounds(1).y, 0.0f, "tallest item at top");
    ExpectNear(flex.GetItemBounds(0).height, 20.0f, "center keeps own height");

    flex.SetDefinition(Engine::UI::MakeFlexDefinition(UIFlexDirection::Row, UIFlexJustify::Start,
                                                     UIFlexAlign::Stretch));
    flex.MarkMeasureDirty();
    ASSERT_TRUE(flex.Measure(200.0f, 60.0f));
    ASSERT_TRUE(flex.Arrange(0.0f, 0.0f));
    ExpectNear(flex.GetItemBounds(0).height, 60.0f, "stretch fills line cross axis");

    // 交叉轴拉伸到容器高：矮项也必须与容器同高（这是 noWrap 的关键行为）。
    ASSERT_TRUE(flex.Measure(200.0f, 120.0f));
    ASSERT_TRUE(flex.Arrange(0.0f, 0.0f));
    ExpectNear(flex.GetItemBounds(0).height, 120.0f, "stretch follows the container");
}

TEST(UIFlexWrap, WrapsWhenMainAxisOverflows) {
    UIFlex flex;
    UIFlex::Definition def = Engine::UI::MakeFlexDefinition(UIFlexDirection::Row, UIFlexJustify::Start,
                                                            UIFlexAlign::Stretch, 8.0f);
    def.wrap = UIFlexWrap::Wrap;
    def.crossGap = 4.0f;
    flex.SetDefinition(def);

    for (int i = 0; i < 4; ++i) flex.AddItem(UIFlexItemSpec::Fixed(100.0f), 0.0f, 30.0f);

    // 100 + 8 + 100 = 208 <= 220；再加第三个 308 > 220 -> 换行
    ASSERT_TRUE(flex.Measure(220.0f, 200.0f));
    ASSERT_TRUE(flex.Arrange(0.0f, 0.0f));

    EXPECT_EQ(flex.GetLineCount(), 2) << "4 x 100 with 8 gap wraps into 2 lines";
    ExpectNear(flex.GetItemBounds(2).y, 34.0f, "second line offset by row height + crossGap");
    ExpectNear(flex.GetContentBounds().height, 64.0f, "2 * 30 + 4 crossGap");
}

TEST(UIFlexDirty, MeasurementIsReusedAndArrangeOnlyMoveIsCheap) {
    UIFlex flex;
    flex.SetDefinition(Engine::UI::MakeFlexDefinition(UIFlexDirection::Row));
    flex.AddItem(UIFlexItemSpec::Fixed(120.0f), 0.0f, 20.0f);
    flex.AddItem(UIFlexItemSpec::Grow(1.0f), 0.0f, 20.0f);

    ASSERT_TRUE(flex.Measure(400.0f, 100.0f));
    EXPECT_EQ(flex.GetMeasurePassCount(), 1u);
    EXPECT_FALSE(flex.Measure(400.0f, 100.0f)) << "unchanged input must reuse";
    EXPECT_EQ(flex.GetMeasurePassCount(), 1u);

    ASSERT_TRUE(flex.Arrange(0.0f, 0.0f));
    EXPECT_EQ(flex.GetArrangePassCount(), 1u);
    flex.MarkArrangeDirty();
    EXPECT_FALSE(flex.Measure(400.0f, 100.0f));
    ASSERT_TRUE(flex.Arrange(15.0f, 0.0f));
    ExpectNear(flex.GetItemBounds(0).x, 15.0f, "moved origin");

    // 可用宽度变化必须重新解析主轴分配（否则 grow 会算错）。
    flex.MarkMeasureDirty();
    ASSERT_TRUE(flex.Measure(500.0f, 100.0f));
    ASSERT_TRUE(flex.Arrange(0.0f, 0.0f)) << "bounds are only written by Arrange";
    ExpectNear(flex.GetItemBounds(1).width, 380.0f, "grow re-evaluated at new width");
}

// ────────────────────────────────────────────────────────────
// UIAnchor
// ────────────────────────────────────────────────────────────

TEST(UIAnchorSolve, FillTracksContainerWithInsets) {
    UIAnchor anchor;
    const int32 fill = anchor.AddItem(UIAnchorSpec::Fill(8.0f));
    const int32 topLeft = anchor.AddItem(UIAnchorSpec::TopLeft(16.0f, 20.0f, 120.0f, 40.0f));

    ASSERT_TRUE(anchor.Solve(UIBounds{0.0f, 0.0f, 400.0f, 300.0f}));

    const UIBounds filled = anchor.GetItemBounds(fill);
    ExpectNear(filled.x, 8.0f, "fill left inset");
    ExpectNear(filled.y, 8.0f, "fill top inset");
    ExpectNear(filled.width, 384.0f, "fill width");
    ExpectNear(filled.height, 284.0f, "fill height");

    const UIBounds corner = anchor.GetItemBounds(topLeft);
    ExpectNear(corner.x, 16.0f, "top-left x");
    ExpectNear(corner.y, 20.0f, "top-left y");
    ExpectNear(corner.width, 120.0f, "fixed width");
    ExpectNear(corner.height, 40.0f, "fixed height");
}

TEST(UIAnchorSolve, StretchModesFollowOneAxisOnly) {
    UIAnchor anchor;

    UIAnchorSpec stretchX;
    stretchX.mode = Engine::UI::UIAnchorMode::StretchX;
    stretchX.anchors = Engine::UI::UIAnchorPoints::StretchX();
    stretchX.offset = UIThickness(10.0f, 12.0f, 10.0f, 0.0f);
    stretchX.height = 40.0f;

    UIAnchorSpec stretchY;
    stretchY.mode = Engine::UI::UIAnchorMode::StretchY;
    stretchY.anchors = Engine::UI::UIAnchorPoints::StretchY();
    stretchY.offset = UIThickness(0.0f, 0.0f, 0.0f, 0.0f);
    stretchY.width = 60.0f;

    const int32 x = anchor.AddItem(stretchX);
    const int32 y = anchor.AddItem(stretchY);

    ASSERT_TRUE(anchor.Solve(UIBounds{0.0f, 0.0f, 500.0f, 200.0f}));

    const UIBounds bx = anchor.GetItemBounds(x);
    ExpectNear(bx.x, 10.0f, "stretchX left");
    ExpectNear(bx.width, 480.0f, "stretchX spans container minus insets");
    ExpectNear(bx.height, 40.0f, "stretchX fixed height");

    const UIBounds by = anchor.GetItemBounds(y);
    ExpectNear(by.width, 60.0f, "stretchY fixed width");
    ExpectNear(by.height, 200.0f, "stretchY spans container height");
}

TEST(UIAnchorSolve, CenterOffsetIsHalfSizeAware) {
    UIAnchor anchor;
    const int32 centered = anchor.AddItem(UIAnchorSpec::Center(0.0f, 0.0f, 100.0f, 50.0f));

    ASSERT_TRUE(anchor.Solve(UIBounds{0.0f, 0.0f, 400.0f, 300.0f}));
    const UIBounds b = anchor.GetItemBounds(centered);
    ExpectNear(b.x, 150.0f, "centered x = (400-100)/2");
    ExpectNear(b.y, 125.0f, "centered y = (300-50)/2");
}

TEST(UIAnchorSolve, SolveCountsPassesAndOutOfRangeIsEmpty) {
    UIAnchor anchor;
    anchor.AddItem(UIAnchorSpec::Fill(0.0f));
    EXPECT_EQ(anchor.GetArrangePassCount(), 0u);
    ASSERT_TRUE(anchor.Solve(UIBounds{0.0f, 0.0f, 100.0f, 100.0f}));
    EXPECT_EQ(anchor.GetArrangePassCount(), 1u);
    EXPECT_TRUE(anchor.IsItemArranged(0));
    EXPECT_LT(anchor.GetItemBounds(99).width, 0.001f) << "out of range -> empty";
}

TEST(UIAnchorSolve, ClearItemsForcesResolve) {
    UIAnchor anchor;
    anchor.AddItem(UIAnchorSpec::Fill(4.0f));
    ASSERT_TRUE(anchor.Solve(UIBounds{0.0f, 0.0f, 200.0f, 100.0f}));
    EXPECT_TRUE(anchor.IsDirty() == false);

    anchor.ClearItems();
    EXPECT_EQ(anchor.GetItemCount(), 0);
    EXPECT_TRUE(anchor.IsDirty());
}

// ────────────────────────────────────────────────────────────
// UIControl two-phase layout + dirty propagation
// ────────────────────────────────────────────────────────────

namespace {

UIControlStyle StyleAt(int32 row, int32 column, int32 columnSpan = 1) {
    UIControlStyle style;
    style.row = row;
    style.column = column;
    style.columnSpan = columnSpan;
    return style;
}

} // namespace

TEST(UIControlTree, GridChildrenGetTrackBoundsFromDpiIndependentMath) {
    UIControlRoot root(std::make_unique<UIControl>("root"));
    UIControl* rootControl = root.GetRoot();
    ASSERT_NE(rootControl, nullptr);
    rootControl->SetLayout(UIControlLayout::Grid);
    rootControl->SetGridDefinition(Engine::UI::MakeGridDefinition(
        {Engine::UI::UIGridTrack::Fixed(200.0f), Engine::UI::UIGridTrack::Fraction(1.0f)},
        {Engine::UI::UIGridTrack::Fixed(64.0f), Engine::UI::UIGridTrack::Fixed(64.0f)},
        0.0f, 8.0f));

    UIControl* left = rootControl->AddChild("left");
    left->SetStyle(StyleAt(0, 0));
    UIControl* rightTop = rootControl->AddChild("right-top");
    rightTop->SetStyle(StyleAt(0, 1));
    UIControl* rightBottom = rootControl->AddChild("right-bottom");
    rightBottom->SetStyle(StyleAt(1, 1));

    UILayoutEnvironment env;
    env.dpiScale = 1.0f;
    root.SetViewport(1024.0f, 768.0f, env);
    ASSERT_TRUE(root.Layout());

    ExpectNear(left->GetBounds().x, 0.0f, "left column origin");
    ExpectNear(left->GetBounds().width, 200.0f, "fixed column width");
    ExpectNear(left->GetBounds().height, 64.0f, "row height");

    ExpectNear(rightTop->GetBounds().x, 200.0f, "right column starts after fixed");
    ExpectNear(rightTop->GetBounds().width, 824.0f, "fraction takes the remainder");
    ExpectNear(rightBottom->GetBounds().y, 72.0f, "row 1 offset by height + rowGap");
}

TEST(UIControlTree, LayoutIsIdempotentUntilSomethingIsMarkedDirty) {
    UIControlRoot root(std::make_unique<UIControl>("root"));
    UIControl* rootControl = root.GetRoot();
    rootControl->SetLayout(UIControlLayout::Flex);
    rootControl->SetFlexDefinition(Engine::UI::MakeFlexDefinition(UIFlexDirection::Column));

    UIControl* a = rootControl->AddChild("a");
    a->SetPreferredSize(0.0f, 40.0f);
    UIControl* b = rootControl->AddChild("b");
    b->SetPreferredSize(0.0f, 40.0f);

    UILayoutEnvironment env;
    root.SetViewport(800.0f, 600.0f, env);
    ASSERT_TRUE(root.Layout());
    EXPECT_EQ(root.GetLayoutPassCount(), 1u);

    // 第二帧：没有任何变更 -> 不得重跑 Measure/Arrange
    EXPECT_FALSE(root.Layout());
    EXPECT_EQ(root.GetLayoutPassCount(), 1u);
    EXPECT_EQ(rootControl->GetMeasurePassCount(), 1u);
    EXPECT_EQ(rootControl->GetArrangePassCount(), 1u);

    // 只改子项尺寸 -> measure dirty 冒泡到根 -> 一次完整 pass
    b->SetPreferredSize(0.0f, 80.0f);
    ASSERT_TRUE(root.Layout());
    EXPECT_EQ(root.GetLayoutPassCount(), 2u);
    // Column 主轴是高度：新增的 preferred height 直接进入主轴分配；
    // Align::Stretch 影响的是交叉轴（宽度），所以两者都拉满 800。
    ExpectNear(a->GetBounds().height, 40.0f, "untouched item keeps its main size");
    ExpectNear(b->GetBounds().height, 80.0f, "changed item height respected");
    ExpectNear(a->GetBounds().width, 800.0f, "column stretch widens cross axis");
    ExpectNear(b->GetBounds().y, 40.0f, "second item stacked below the first");
}

TEST(UIControlTree, HidingChildReclaimsSpaceAndBubblesDirty) {
    UIControlRoot root(std::make_unique<UIControl>("root"));
    UIControl* rootControl = root.GetRoot();
    rootControl->SetLayout(UIControlLayout::Flex);
    rootControl->SetFlexDefinition(Engine::UI::MakeFlexDefinition(UIFlexDirection::Row));

    UIControl* a = rootControl->AddChild("a");
    a->SetPreferredSize(120.0f, 40.0f);
    UIControl* b = rootControl->AddChild("b");
    b->SetPreferredSize(120.0f, 40.0f);

    UILayoutEnvironment env;
    root.SetViewport(400.0f, 100.0f, env);
    ASSERT_TRUE(root.Layout());
    ExpectNear(b->GetBounds().x, 120.0f, "second item after first");

    b->SetVisible(false);
    EXPECT_TRUE(rootControl->IsMeasureDirty()) << "visibility must bubble to the root";
    ASSERT_TRUE(root.Layout());
    ExpectNear(b->GetBounds().width, 0.0f, "hidden item collapses");
}

TEST(UIControlTree, DpiAndSafeAreaOnlyAffectThePhysicalConversion) {
    UIControlRoot root(std::make_unique<UIControl>("root"));
    UIControl* rootControl = root.GetRoot();
    rootControl->SetLayout(UIControlLayout::Anchor);

    UIControlStyle fillStyle;
    fillStyle.anchor = UIAnchorSpec::Fill(0.0f);
    UIControl* fill = rootControl->AddChild("fill");
    fill->SetStyle(fillStyle);

    // 逻辑 1280x720 @2x + 刘海 8 逻辑像素
    UILayoutEnvironment env;
    env.dpiScale = 2.0f;
    env.safeArea = UIThickness(8.0f, 4.0f, 8.0f, 4.0f);
    root.SetViewport(1280.0f, 720.0f, env);
    ASSERT_TRUE(root.Layout());

    const UIBounds safe = root.GetSafeContentBounds();
    ExpectNear(safe.x, 16.0f, "safe area left in physical px");
    ExpectNear(safe.width, 1248.0f, "safe width in physical px");

    // 子项 bounds 是逻辑像素：物理尺寸由调用方 ToPixels 转换，不能双重缩放。
    ExpectNear(fill->GetBounds().x, 16.0f, "anchor solves in the environment's unit");
    ExpectNear(env.ToPixels(100.0f), 200.0f, "logical->physical helper");

    // DPI 变化必须让布局重跑（否则图集/命中区域会错位）。
    UILayoutEnvironment env2 = env;
    env2.dpiScale = 1.0f;
    root.SetViewport(1280.0f, 720.0f, env2);
    ASSERT_TRUE(root.Layout());
    const UIBounds safe2 = root.GetSafeContentBounds();
    ExpectNear(safe2.x, 8.0f, "safe area re-evaluated at 1x");
}


} // namespace

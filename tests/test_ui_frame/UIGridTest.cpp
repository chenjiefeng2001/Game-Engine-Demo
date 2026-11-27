// UI-LAYOUT-1 gate: UIGrid Fixed/Auto/Fraction/Span/Gap + two-phase layout
// dirty flags + DPI/SafeArea math. Pure CPU, no GL dependency.
#include <gtest/gtest.h>

#include "Engine/UI/Layout/UIGrid.h"

using Engine::UI::MakeGridDefinition;
using Engine::UI::UIBounds;
using Engine::UI::UIGrid;
using Engine::UI::UIGridPlacement;
using Engine::UI::UIGridTrack;
using Engine::UI::UILayoutEnvironment;
using Engine::UI::UIThickness;

namespace {

constexpr float kEps = 1e-3f;

void ExpectNear(float actual, float expected, const char* what) {
    EXPECT_NEAR(actual, expected, kEps) << what;
}

TEST(UIGridTracks, FixedAndFractionShareRemainingWidth) {
    UIGrid grid;
    grid.SetDefinition(MakeGridDefinition(
        {UIGridTrack::Fixed(200.0f), UIGridTrack::Fraction(3.0f), UIGridTrack::Fraction(1.0f)},
        {UIGridTrack::Fixed(100.0f)},
        0.0f, 0.0f));

    ASSERT_TRUE(grid.Measure(800.0f, 400.0f));
    EXPECT_EQ(grid.GetResolvedColumnCount(), 3);
    ExpectNear(grid.GetColumnSize(0), 200.0f, "fixed column");
    // remaining = 800 - 200 = 600; weights 3:1 -> 450 / 150
    ExpectNear(grid.GetColumnSize(1), 450.0f, "fraction 3/4");
    ExpectNear(grid.GetColumnSize(2), 150.0f, "fraction 1/4");
    ExpectNear(grid.GetRowSize(0), 100.0f, "fixed row");
}

TEST(UIGridTracks, AutoTracksSizeToContentAndFractionTakesWhatsLeft) {
    UIGrid grid;
    grid.SetDefinition(MakeGridDefinition(
        {UIGridTrack::Auto(), UIGridTrack::Fraction(1.0f)},
        {UIGridTrack::Auto()},
        0.0f, 0.0f));

    grid.AddItem(UIGridPlacement{0, 0, 1, 1}, 140.0f, 40.0f);
    grid.AddItem(UIGridPlacement{0, 1, 1, 1}, 0.0f, 0.0f);

    ASSERT_TRUE(grid.Measure(640.0f, 200.0f));
    ExpectNear(grid.GetColumnSize(0), 140.0f, "auto column = widest single-span child");
    ExpectNear(grid.GetColumnSize(1), 500.0f, "fraction fills the remainder");
    ExpectNear(grid.GetRowSize(0), 40.0f, "auto row = tallest child");
}

TEST(UIGridTracks, OctetWeightFractionsSumExactlyToRemainder) {
    // Guard against accumulated float drift: sum(fraction) must equal remaining.
    UIGrid grid;
    std::vector<UIGridTrack> columns;
    for (int i = 0; i < 7; ++i) columns.push_back(UIGridTrack::Fraction(1.0f));

    grid.SetDefinition(MakeGridDefinition(std::move(columns), {UIGridTrack::Fraction(1.0f)}, 0.0f, 0.0f));
    ASSERT_TRUE(grid.Measure(701.0f, 100.0f));

    float sum = 0.0f;
    for (int i = 0; i < grid.GetResolvedColumnCount(); ++i) sum += grid.GetColumnSize(i);
    ExpectNear(sum, 701.0f, "fraction columns must consume the whole width");
}

TEST(UIGridLayout, GapIsChargedOncePerTrackBoundary) {
    UIGrid grid;
    grid.SetDefinition(MakeGridDefinition(
        {UIGridTrack::Fixed(100.0f), UIGridTrack::Fixed(100.0f), UIGridTrack::Fixed(100.0f)},
        {UIGridTrack::Fixed(50.0f), UIGridTrack::Fixed(50.0f)},
        10.0f, 6.0f));

    ASSERT_TRUE(grid.Measure(400.0f, 200.0f));
    ASSERT_TRUE(grid.Arrange(0.0f, 0.0f));

    // 3 columns, 2 boundaries -> +20. 2 rows, 1 boundary -> +6.
    ExpectNear(grid.GetContentBounds().width, 320.0f, "content width with gaps");
    ExpectNear(grid.GetContentBounds().height, 106.0f, "content height with gaps");
}

TEST(UIGridLayout, SpanCrossesTracksAndCountsInteriorGaps) {
    UIGrid grid;
    grid.SetDefinition(MakeGridDefinition(
        {UIGridTrack::Fixed(100.0f), UIGridTrack::Fixed(100.0f), UIGridTrack::Fixed(100.0f)},
        {UIGridTrack::Fixed(40.0f), UIGridTrack::Fixed(40.0f)},
        10.0f, 10.0f));

    grid.AddItem(UIGridPlacement{0, 0, 1, 1}, 0.0f, 0.0f);
    grid.AddItem(UIGridPlacement{0, 1, 1, 1}, 0.0f, 0.0f);
    grid.AddItem(UIGridPlacement{0, 2, 1, 1}, 0.0f, 0.0f);
    // spans all three columns and both rows
    const int32 spanned = grid.AddItem(UIGridPlacement{0, 0, 2, 3}, 0.0f, 0.0f);

    ASSERT_TRUE(grid.Measure(500.0f, 200.0f));
    ASSERT_TRUE(grid.Arrange(20.0f, 30.0f));

    const UIBounds bounds = grid.GetItemBounds(spanned);
    ExpectNear(bounds.x, 20.0f, "span origin x");
    ExpectNear(bounds.y, 30.0f, "span origin y");
    ExpectNear(bounds.width, 320.0f, "3 columns + 2 gaps");
    ExpectNear(bounds.height, 90.0f, "2 rows + 1 gap");
    EXPECT_TRUE(grid.IsItemArranged(spanned));

    // single-span neighbour must keep its own track width
    ExpectNear(grid.GetItemBounds(0).width, 100.0f, "single column width");
}

TEST(UIGridLayout, OutOfRangePlacementIsNotArranged) {
    UIGrid grid;
    grid.SetDefinition(MakeGridDefinition({UIGridTrack::Fixed(100.0f)}, {UIGridTrack::Fixed(100.0f)}, 0.0f, 0.0f));

    const int32 offGrid = grid.AddItem(UIGridPlacement{5, 9, 1, 1}, 0.0f, 0.0f);
    ASSERT_TRUE(grid.Measure(300.0f, 300.0f));
    ASSERT_TRUE(grid.Arrange(0.0f, 0.0f));

    EXPECT_FALSE(grid.IsItemArranged(offGrid));
    EXPECT_TRUE(grid.GetItemBounds(offGrid).IsEmpty());
}

TEST(UIGridDirty, MeasurementIsReusedUntilSomethingChanges) {
    UIGrid grid;
    grid.SetDefinition(MakeGridDefinition({UIGridTrack::Fixed(120.0f), UIGridTrack::Fraction(1.0f)},
                                          {UIGridTrack::Fixed(80.0f)}, 0.0f, 0.0f));
    grid.AddItem(UIGridPlacement{0, 0, 1, 1}, 0.0f, 0.0f);

    ASSERT_TRUE(grid.Measure(500.0f, 300.0f));
    EXPECT_EQ(grid.GetMeasurePassCount(), 1u);

    // Re-measuring with no changes must not resolve tracks again.
    EXPECT_FALSE(grid.Measure(500.0f, 300.0f));
    EXPECT_EQ(grid.GetMeasurePassCount(), 1u);

    ASSERT_TRUE(grid.Arrange(0.0f, 0.0f));
    EXPECT_EQ(grid.GetArrangePassCount(), 1u);

    // Move-only change: no Measure, one extra Arrange.
    grid.MarkArrangeDirty();
    EXPECT_FALSE(grid.Measure(500.0f, 300.0f));
    EXPECT_EQ(grid.GetMeasurePassCount(), 1u);
    ASSERT_TRUE(grid.Arrange(10.0f, 5.0f));
    EXPECT_EQ(grid.GetArrangePassCount(), 2u);
    ExpectNear(grid.GetItemBounds(0).x, 10.0f, "moved origin x");

    // Content change must dirty Measure and keep Arrange in sync.
    grid.SetItemContentSize(0, 300.0f, 90.0f);
    EXPECT_TRUE(grid.IsMeasureDirty());
    EXPECT_TRUE(grid.IsArrangeDirty());
    ASSERT_TRUE(grid.Measure(500.0f, 300.0f));
    EXPECT_EQ(grid.GetMeasurePassCount(), 2u);
    ASSERT_TRUE(grid.Arrange(0.0f, 0.0f));
    EXPECT_EQ(grid.GetArrangePassCount(), 3u);
}

TEST(UIGridDirty, ArrangeBeforeMeasureReturnsFalse) {
    UIGrid grid;
    grid.SetDefinition(MakeGridDefinition({UIGridTrack::Fixed(100.0f)}, {UIGridTrack::Fixed(100.0f)}, 0.0f, 0.0f));
    EXPECT_FALSE(grid.Arrange(0.0f, 0.0f));
    EXPECT_EQ(grid.GetArrangePassCount(), 0u);
}

TEST(UIGridDpi, LogicalSizesConvertToPhysicalAndBack) {
    UILayoutEnvironment env;
    env.dpiScale = 1.5f;

    ExpectNear(env.ToPixels(100.0f), 150.0f, "logical->physical");
    ExpectNear(env.ToLogical(150.0f), 100.0f, "physical->logical");
    // Degenerate scale must not divide by zero.
    env.dpiScale = 0.0f;
    ExpectNear(env.ToLogical(42.0f), 42.0f, "zero scale fallback");
}

TEST(UIGridDpi, SafeAreaInsetsInPhysicalPixelsClampNegativeSpace) {
    UILayoutEnvironment env;
    env.dpiScale = 2.0f;
    env.safeArea = UIThickness(8.0f, 4.0f, 8.0f, 4.0f); // logical

    const UIThickness px = env.SafeAreaInPixels();
    ExpectNear(px.left, 16.0f, "safe area left px");
    ExpectNear(px.top, 8.0f, "safe area top px");

    const bool ok = true;
    const UIBounds frame{0.0f, 0.0f, 400.0f, 300.0f}; // physical
    const UIBounds usable = env.ApplySafeArea(frame);
    ExpectNear(usable.x, 16.0f, "usable x");
    ExpectNear(usable.y, 8.0f, "usable y");
    ExpectNear(usable.width, 368.0f, "usable width");
    ExpectNear(usable.height, 284.0f, "usable height");
    (void)ok;

    // A frame smaller than the insets must yield an empty (not negative) rect.
    const UIBounds tiny{0.0f, 0.0f, 10.0f, 10.0f};
    const UIBounds clipped = env.ApplySafeArea(tiny);
    EXPECT_TRUE(clipped.IsEmpty());
    ExpectNear(clipped.width, 0.0f, "clamped width");
    ExpectNear(clipped.height, 0.0f, "clamped height");
}

TEST(UIGridDpi, LayoutOutputIsStableAcrossDpiForLogicalInputs) {
    // Regression guard: the grid must consume logical pixels only. The physical
    // rect of an item is logical bounds * dpiScale, with no double application.
    UIGrid grid;
    grid.SetDefinition(MakeGridDefinition({UIGridTrack::Fixed(200.0f)}, {UIGridTrack::Fixed(100.0f)}, 0.0f, 0.0f));
    grid.AddItem(UIGridPlacement{0, 0, 1, 1}, 0.0f, 0.0f);

    ASSERT_TRUE(grid.Measure(200.0f, 100.0f));
    ASSERT_TRUE(grid.Arrange(0.0f, 0.0f));

    UILayoutEnvironment env;
    env.dpiScale = 2.0f;
    ExpectNear(env.ToPixels(grid.GetItemBounds(0).width), 400.0f, "200 logical @2x");
    ExpectNear(env.ToPixels(grid.GetItemBounds(0).height), 200.0f, "100 logical @2x");
}

TEST(UIGridItems, ClearRemovesItemsAndForcesRemeasure) {
    UIGrid grid;
    grid.SetDefinition(MakeGridDefinition({UIGridTrack::Auto()}, {UIGridTrack::Auto()}, 0.0f, 0.0f));
    grid.AddItem(UIGridPlacement{0, 0, 1, 1}, 200.0f, 60.0f);
    ASSERT_TRUE(grid.Measure(400.0f, 200.0f));
    ExpectNear(grid.GetColumnSize(0), 200.0f, "auto sized by item");

    grid.ClearItems();
    EXPECT_EQ(grid.GetItemCount(), 0);
    EXPECT_TRUE(grid.IsMeasureDirty());
    ASSERT_TRUE(grid.Measure(400.0f, 200.0f));
    ExpectNear(grid.GetColumnSize(0), 0.0f, "no items -> auto track collapses");
}

} // namespace

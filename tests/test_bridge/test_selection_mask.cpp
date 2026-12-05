#include <gtest/gtest.h>
#include "ViewportSelectionMask.h"

#include <string>
#include <vector>

namespace {

using EngineHostBridge::ViewportSelectionMask::Contains;
using EngineHostBridge::ViewportSelectionMask::Kind;
using EngineHostBridge::ViewportSelectionMask::ParsePolygon;
using EngineHostBridge::ViewportSelectionMask::Shape;

Shape MakeBox(float x0, float y0, float x1, float y1) {
    Shape shape{};
    shape.kind = Kind::Box;
    shape.minX = x0;
    shape.minY = y0;
    shape.maxX = x1;
    shape.maxY = y1;
    return shape;
}

TEST(ViewportSelectionMask, BoxMatchesInclusiveBounds) {
    const Shape box = MakeBox(10.0f, 20.0f, 40.0f, 60.0f);
    EXPECT_TRUE(Contains(box, 10.0f, 20.0f));
    EXPECT_TRUE(Contains(box, 40.0f, 60.0f));
    EXPECT_TRUE(Contains(box, 25.0f, 40.0f));
    EXPECT_FALSE(Contains(box, 9.0f, 40.0f));
    EXPECT_FALSE(Contains(box, 41.0f, 40.0f));
    EXPECT_FALSE(Contains(box, 25.0f, 19.0f));
    EXPECT_FALSE(Contains(box, 25.0f, 61.0f));
}

TEST(ViewportSelectionMask, CircleIsClosedAndRadiusAware) {
    Shape circle{};
    circle.kind = Kind::Circle;
    circle.centerX = 50.0f;
    circle.centerY = 50.0f;
    circle.radius = 10.0f;
    EXPECT_TRUE(Contains(circle, 50.0f, 50.0f));
    EXPECT_TRUE(Contains(circle, 60.0f, 50.0f));
    EXPECT_FALSE(Contains(circle, 61.0f, 50.0f));
    // Points on the corner of the bounding box lie outside the circle.
    EXPECT_FALSE(Contains(circle, 50.0f + 8.0f, 50.0f + 8.0f));
}

TEST(ViewportSelectionMask, PolygonUsesEvenOddFill) {
    const float triangle[] = {0.0f, 0.0f, 100.0f, 0.0f, 50.0f, 100.0f};
    Shape polygon{};
    polygon.kind = Kind::Polygon;
    polygon.points = triangle;
    polygon.pointCount = 3;
    EXPECT_TRUE(Contains(polygon, 50.0f, 40.0f));
    EXPECT_FALSE(Contains(polygon, 10.0f, 80.0f));
    EXPECT_FALSE(Contains(polygon, 98.0f, 50.0f));
}

TEST(ViewportSelectionMask, PolygonConcaveRegionHonoursHole) {
    // A "U" shape: the centre notch must be excluded by even-odd fill.
    const float u[] = {
        0.0f, 0.0f, 60.0f, 0.0f, 60.0f, 80.0f, 40.0f, 80.0f,
        40.0f, 20.0f, 20.0f, 20.0f, 20.0f, 80.0f, 0.0f, 80.0f};
    Shape polygon{};
    polygon.kind = Kind::Polygon;
    polygon.points = u;
    polygon.pointCount = 8;
    EXPECT_TRUE(Contains(polygon, 10.0f, 10.0f));
    EXPECT_TRUE(Contains(polygon, 50.0f, 40.0f));
    EXPECT_FALSE(Contains(polygon, 30.0f, 40.0f));
}

TEST(ViewportSelectionMask, ParsePolygonAcceptsWireFormat) {
    std::vector<float> points;
    std::string error;
    ASSERT_TRUE(ParsePolygon("0,0;10,0;10,10", points, &error)) << error;
    EXPECT_EQ(points.size(), 6u);
    EXPECT_FLOAT_EQ(points[0], 0.0f);
    EXPECT_FLOAT_EQ(points[4], 10.0f);
}

TEST(ViewportSelectionMask, ParsePolygonToleratesWhitespaceAndTrailingSemicolon) {
    std::vector<float> points;
    std::string error;
    ASSERT_TRUE(ParsePolygon(" 1 , 2 ; 3 , 4 ; 5 , 6 ; ", points, &error))
        << error;
    EXPECT_EQ(points.size(), 6u);
}

TEST(ViewportSelectionMask, ParsePolygonRejectsBadInput) {
    std::vector<float> points;
    std::string error;
    EXPECT_FALSE(ParsePolygon(nullptr, points, &error));
    EXPECT_FALSE(ParsePolygon("", points, &error));
    EXPECT_FALSE(ParsePolygon("1,2;3,4", points, &error));
    EXPECT_FALSE(ParsePolygon("1,2;3,4;x,6", points, &error));
    EXPECT_FALSE(ParsePolygon("1,2;3,4;5,6;garbage", points, &error));
}

TEST(ViewportSelectionMask, ParsePolygonEnforcesPointBudget) {
    std::vector<float> points;
    std::string error;
    std::string tooMany;
    for (int i = 0; i < 258; ++i) {
        if (i != 0) tooMany += ';';
        tooMany += std::to_string(i) + "," + std::to_string(i);
    }
    EXPECT_FALSE(ParsePolygon(tooMany.c_str(), points, &error));
    EXPECT_EQ(points.size(), 0u);
}

} // namespace

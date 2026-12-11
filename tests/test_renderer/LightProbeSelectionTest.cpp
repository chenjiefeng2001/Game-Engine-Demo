#include "Engine/Core/RHI/MeshRenderer.h"

#include <gtest/gtest.h>

#include <cmath>

namespace {

using Engine::MeshRenderer;
using Engine::Vec3;

TEST(LightProbeSelectionTest, EmptyAndOutOfRangeYieldNoProbe) {
    const std::vector<MeshRenderer::LightProbeCapture> none;
    const auto empty = MeshRenderer::SelectLightProbes(none, Vec3{0, 0, 0});
    EXPECT_EQ(empty.best, nullptr);
    EXPECT_EQ(empty.second, nullptr);
    EXPECT_FLOAT_EQ(empty.bestWeight, 0.0f);

    const std::vector<MeshRenderer::LightProbeCapture> far = {
        {Vec3{100.0f, 0, 0}, 1.0f, 7},
        {Vec3{0, 0, 0}, 0.0f, 9}, // zero range never selected
        {Vec3{0, 0, 0}, 5.0f, 0}, // texture-less capture never selected
    };
    const auto missed = MeshRenderer::SelectLightProbes(far, Vec3{0, 0, 0});
    EXPECT_EQ(missed.best, nullptr);
}

TEST(LightProbeSelectionTest, NearestTwoWithSmoothFalloff) {
    const std::vector<MeshRenderer::LightProbeCapture> captures = {
        {Vec3{3.0f, 0, 0}, 5.0f, 11},
        {Vec3{0, 0, 0}, 5.0f, 22},
        {Vec3{0, 4.0f, 0}, 5.0f, 33},
    };
    const auto selection =
        MeshRenderer::SelectLightProbes(captures, Vec3{0, 0, 0});
    ASSERT_NE(selection.best, nullptr);
    EXPECT_EQ(selection.best->colorTexture, 22u);
    EXPECT_FLOAT_EQ(selection.bestWeight, 1.0f);
    ASSERT_NE(selection.second, nullptr);
    // Second at distance 3 of range 5: t=0.4, smoothstep = 0.352.
    EXPECT_EQ(selection.second->colorTexture, 11u);
    EXPECT_NEAR(selection.secondWeight, 0.352f, 1e-5f);
}

TEST(LightProbeSelectionTest, SingleProbeHasNoSecond) {
    const std::vector<MeshRenderer::LightProbeCapture> captures = {
        {Vec3{1.0f, 0, 0}, 4.0f, 5},
    };
    const auto selection =
        MeshRenderer::SelectLightProbes(captures, Vec3{0, 0, 0});
    ASSERT_NE(selection.best, nullptr);
    EXPECT_EQ(selection.second, nullptr);
    // t = 1 - 1/4 = 0.75, smoothstep = 0.84375.
    EXPECT_NEAR(selection.bestWeight, 0.84375f, 1e-5f);
}

} // namespace

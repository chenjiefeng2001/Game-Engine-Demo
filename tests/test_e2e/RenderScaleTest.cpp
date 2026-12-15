// Application::ScaledRenderSize (renderScale plumbing): identity at
// scale 1, round-half-away at fractional scales, >=1px clamp, and
// non-finite/non-positive scales degrade to identity.

#include <gtest/gtest.h>

#include <limits>

#include "Engine/Application.h"

using namespace Engine;

namespace {
void Scaled(uint32_t w, uint32_t h, float s, uint32_t* ow, uint32_t* oh) {
    Application::ScaledRenderSize(w, h, s, ow, oh);
}
} // namespace

TEST(RenderScaleSize, IdentityAtScaleOne) {
    uint32_t w = 0, h = 0;
    Scaled(1920, 1080, 1.0f, &w, &h);
    EXPECT_EQ(w, 1920u);
    EXPECT_EQ(h, 1080u);
}

TEST(RenderScaleSize, HalvesAndDoubles) {
    uint32_t w = 0, h = 0;
    Scaled(1920, 1080, 0.5f, &w, &h);
    EXPECT_EQ(w, 960u);
    EXPECT_EQ(h, 540u);
    Scaled(1280, 720, 2.0f, &w, &h);
    EXPECT_EQ(w, 2560u);
    EXPECT_EQ(h, 1440u);
}

TEST(RenderScaleSize, RoundsHalfAwayFromZero) {
    uint32_t w = 0, h = 0;
    Scaled(801, 601, 0.5f, &w, &h);
    EXPECT_EQ(w, 401u);
    EXPECT_EQ(h, 301u);
}

TEST(RenderScaleSize, ClampsToAtLeastOnePixel) {
    uint32_t w = 0, h = 0;
    Scaled(2, 2, 0.25f, &w, &h);
    EXPECT_EQ(w, 1u);
    EXPECT_EQ(h, 1u);
    Scaled(1, 1, 0.25f, &w, &h);
    EXPECT_EQ(w, 1u);
    EXPECT_EQ(h, 1u);
}

TEST(RenderScaleSize, InvalidScalesFallBackToIdentity) {
    uint32_t w = 0, h = 0;
    Scaled(800, 600, 0.0f, &w, &h);
    EXPECT_EQ(w, 800u);
    EXPECT_EQ(h, 600u);
    Scaled(800, 600, -1.5f, &w, &h);
    EXPECT_EQ(w, 800u);
    Scaled(800, 600, std::numeric_limits<float>::quiet_NaN(), &w, &h);
    EXPECT_EQ(w, 800u);
    EXPECT_EQ(h, 600u);
    Scaled(800, 600, std::numeric_limits<float>::infinity(), &w, &h);
    EXPECT_EQ(w, 800u);
}

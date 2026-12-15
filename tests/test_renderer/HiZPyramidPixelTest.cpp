// HiZPyramid generation verification: a known non-power-of-two depth
// texture (13x11) must downsample level-by-level to the CPU reference
// min-pyramid (ceil sizes, edge-clamped 2x2 min). Also pins the pure
// size math (LevelDim / LevelCountFor) without a GL context.

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include "Engine/Core/IGraphicsFactory.h"
#include "Engine/Core/IRenderContext.h"
#include "Engine/OpenGL/OpenGLContext.h"
#include "Engine/OpenGL/OpenGLGraphicsFactory.h"
#include "Engine/Rendering/HiZPyramid.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

namespace {

using Engine::Rendering::HiZPyramid;

TEST(HiZPyramidSize, LevelDimCeilHalves) {
    EXPECT_EQ(HiZPyramid::LevelDim(13, 0), 13u);
    EXPECT_EQ(HiZPyramid::LevelDim(13, 1), 7u);
    EXPECT_EQ(HiZPyramid::LevelDim(13, 2), 4u);
    EXPECT_EQ(HiZPyramid::LevelDim(13, 3), 2u);
    EXPECT_EQ(HiZPyramid::LevelDim(13, 4), 1u);
    EXPECT_EQ(HiZPyramid::LevelDim(16, 4), 1u);
    EXPECT_EQ(HiZPyramid::LevelDim(1, 5), 1u);
    EXPECT_EQ(HiZPyramid::LevelDim(0, 0), 0u);
}

TEST(HiZPyramidSize, LevelForRectPicksFloorLog2Clamped) {
    EXPECT_EQ(HiZPyramid::LevelForRect(1, 1, 5), 0u);
    EXPECT_EQ(HiZPyramid::LevelForRect(2, 1, 5), 1u);
    EXPECT_EQ(HiZPyramid::LevelForRect(3, 3, 5), 1u);
    EXPECT_EQ(HiZPyramid::LevelForRect(4, 1, 5), 2u);
    EXPECT_EQ(HiZPyramid::LevelForRect(13, 11, 5), 3u);
    EXPECT_EQ(HiZPyramid::LevelForRect(1920, 1080, 12), 10u);
    EXPECT_EQ(HiZPyramid::LevelForRect(1920, 1080, 3), 2u);
    EXPECT_EQ(HiZPyramid::LevelForRect(64, 64, 0), 0u);
}

TEST(HiZPyramidSize, LevelCountForEndsAtOneByOne) {
    EXPECT_EQ(HiZPyramid::LevelCountFor(1, 1), 1u);
    EXPECT_EQ(HiZPyramid::LevelCountFor(16, 16), 5u);
    EXPECT_EQ(HiZPyramid::LevelCountFor(13, 11), 5u);
    EXPECT_EQ(HiZPyramid::LevelCountFor(1920, 1080), 12u);
}

TEST(HiZPyramidPixel, MinPyramidMatchesCpuReference) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(64, 64, "HiZPyramid", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        GTEST_SKIP() << "GL 4.6 context unavailable; pixel test did not run";
    }
    glfwMakeContextCurrent(window);

    std::unique_ptr<Engine::OpenGLGraphicsFactory> factory =
        std::make_unique<Engine::OpenGLGraphicsFactory>();
    std::unique_ptr<Engine::IRenderContext> context =
        factory->CreateRenderContext(static_cast<void*>(window));
    if (!context) {
        glfwDestroyWindow(window);
        glfwTerminate();
        GTEST_SKIP() << "CreateRenderContext returned null; pixel test skipped";
    }
    glfwMakeContextCurrent(window);
    context->Init();
    context->OnResize(64, 64);

    GladGLContext& gl =
        static_cast<Engine::OpenGLContext&>(*context).GetGL();

    constexpr uint32_t kW = 13;
    constexpr uint32_t kH = 11;
    std::vector<float> depth(kW * kH);
    for (uint32_t y = 0; y < kH; ++y) {
        for (uint32_t x = 0; x < kW; ++x) {
            const float t = static_cast<float>(x + y * kW) /
                            static_cast<float>(kW * kH - 1);
            depth[y * kW + x] = 0.05f + 0.9f * t;
        }
    }

    GLuint depthTex = 0;
    gl.GenTextures(1, &depthTex);
    gl.BindTexture(GL_TEXTURE_2D, depthTex);
    gl.TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32F,
                  static_cast<GLint>(kW), static_cast<GLint>(kH), 0,
                  GL_DEPTH_COMPONENT, GL_FLOAT, depth.data());
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    HiZPyramid pyramid(gl);
    ASSERT_TRUE(pyramid.BuildFromDepthTexture(depthTex, kW, kH))
        << "HiZPyramid build failed";
    ASSERT_TRUE(pyramid.IsReady());
    ASSERT_NE(pyramid.Texture(), 0u);
    const uint32_t levels = pyramid.LevelCount();
    ASSERT_EQ(levels, HiZPyramid::LevelCountFor(kW, kH));

    // CPU reference: level 0 copy, then ceil-sized 2x2 min with the
    // same edge-clamp semantics as the shader.
    std::vector<std::vector<float>> refLevels;
    refLevels.push_back(depth);
    for (uint32_t l = 1; l < levels; ++l) {
        const uint32_t pw = HiZPyramid::LevelDim(kW, l - 1);
        const uint32_t ph = HiZPyramid::LevelDim(kH, l - 1);
        const uint32_t cw = HiZPyramid::LevelDim(kW, l);
        const uint32_t ch = HiZPyramid::LevelDim(kH, l);
        const std::vector<float>& prev = refLevels[l - 1];
        std::vector<float> cur(cw * ch);
        auto sample = [&](uint32_t x, uint32_t y) {
            x = std::min(x, pw - 1);
            y = std::min(y, ph - 1);
            return prev[y * pw + x];
        };
        for (uint32_t y = 0; y < ch; ++y) {
            for (uint32_t x = 0; x < cw; ++x) {
                float m = sample(2 * x, 2 * y);
                m = std::min(m, sample(2 * x + 1, 2 * y));
                m = std::min(m, sample(2 * x, 2 * y + 1));
                m = std::min(m, sample(2 * x + 1, 2 * y + 1));
                cur[y * cw + x] = m;
            }
        }
        refLevels.push_back(std::move(cur));
    }

    for (uint32_t l = 0; l < levels; ++l) {
        uint32_t lw = 0, lh = 0;
        pyramid.LevelSize(l, &lw, &lh);
        ASSERT_EQ(lw, HiZPyramid::LevelDim(kW, l)) << "level " << l;
        ASSERT_EQ(lh, HiZPyramid::LevelDim(kH, l)) << "level " << l;
        ASSERT_NE(pyramid.LevelTexture(l), 0u) << "level " << l;
        gl.BindTexture(GL_TEXTURE_2D, pyramid.LevelTexture(l));
        std::vector<float> got(lw * lh, -1.0f);
        gl.GetTexImage(GL_TEXTURE_2D, 0, GL_RED, GL_FLOAT, got.data());
        const std::vector<float>& want = refLevels[l];
        ASSERT_EQ(got.size(), want.size());
        for (size_t i = 0; i < want.size(); ++i) {
            EXPECT_FLOAT_EQ(got[i], want[i]) << "level " << l << " texel " << i;
        }
    }
    uint32_t ew = 99, eh = 99;
    pyramid.LevelSize(levels + 3, &ew, &eh);
    EXPECT_EQ(ew, 0u);
    EXPECT_EQ(eh, 0u);

    // QueryRectMaxMinDepth vs CPU reference over refLevels.
    const auto refMaxMin = [&](uint32_t level, uint32_t x, uint32_t y,
                               uint32_t w, uint32_t h) {
        const uint32_t lw = HiZPyramid::LevelDim(kW, level);
        const uint32_t lh = HiZPyramid::LevelDim(kH, level);
        const uint32_t x0 = std::min(x, lw), y0 = std::min(y, lh);
        const uint32_t x1 = std::min(x + w, lw), y1 = std::min(y + h, lh);
        float mx = 0.0f;
        bool first = true;
        for (uint32_t yy = y0; yy < y1; ++yy) {
            for (uint32_t xx = x0; xx < x1; ++xx) {
                const float v = refLevels[level][yy * lw + xx];
                if (first || v > mx) { mx = v; first = false; }
            }
        }
        return mx;
    };
    struct QueryCase { uint32_t level, x, y, w, h; };
    for (const QueryCase& q : {QueryCase{0, 0, 0, kW, kH},
                               QueryCase{0, 3, 2, 5, 4},
                               QueryCase{1, 1, 1, 3, 2},
                               QueryCase{2, 0, 0, 2, 3},
                               QueryCase{4, 0, 0, 1, 1},
                               QueryCase{1, 5, 4, 99, 99}}) {
        float got = -1.0f;
        ASSERT_TRUE(pyramid.QueryRectMaxMinDepth(q.level, q.x, q.y, q.w, q.h, &got))
            << "level " << q.level;
        EXPECT_FLOAT_EQ(got, refMaxMin(q.level, q.x, q.y, q.w, q.h))
            << "level " << q.level;
    }
    // Invalid queries fail cleanly.
    float dummy = 0.0f;
    EXPECT_FALSE(pyramid.QueryRectMaxMinDepth(levels, 0, 0, 1, 1, &dummy));
    EXPECT_FALSE(pyramid.QueryRectMaxMinDepth(0, 0, 0, 0, 4, &dummy));
    EXPECT_FALSE(pyramid.QueryRectMaxMinDepth(0, 0, 0, 4, 4, nullptr));

    // Rebuild at a different size must reallocate and still succeed.
    ASSERT_TRUE(pyramid.BuildFromDepthTexture(depthTex, kW, kH));
    ASSERT_TRUE(pyramid.IsReady());

    gl.DeleteTextures(1, &depthTex);
    glfwDestroyWindow(window);
    glfwTerminate();
}

} // namespace

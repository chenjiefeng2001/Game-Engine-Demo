// MeshRenderer Hi-Z occlusion consumption: two cubes aligned on the
// view axis (red near, green far, far fully inside near's silhouette).
// With no callback the center pixel is red. With a recording callback
// that culls only the near cube (nearestForwardDepth < 7), the center
// pixel must become green — proving the callback is invoked at the
// main-pass culling site with sane inputs and actually skips the draw.

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include "SkinningPixelRig.h"

#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/RenderResources/Shader.h"
#include "Engine/Core/IGraphicsFactory.h"
#include "Engine/Core/IRenderContext.h"
#include "Engine/Core/RHI/MeshRenderer.h"
#include "Engine/Core/Renderer/Mesh.h"
#include "Engine/Core/Renderer/PerspectiveCamera.h"
#include "Engine/OpenGL/OpenGLContext.h"
#include "Engine/OpenGL/OpenGLGraphicsFactory.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace {

using Engine::GameObject;
using Engine::MeshComponent;
using Engine::MeshRenderer;
using Engine::PerspectiveCamera;

constexpr int kSize = 128;

TEST(HiZOcclusionPixel, CallbackCullsNearCubeAndRevealsFarCube) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "HiZOcclusion", nullptr, nullptr);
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
    context->OnResize(kSize, kSize);

    GladGLContext& gl =
        static_cast<Engine::OpenGLContext&>(*context).GetGL();

    auto shader = factory->CreateShader(
        Engine::Test::ResolveRepoAssetPath("assets/shaders/3d_lit.vert"),
        Engine::Test::ResolveRepoAssetPath("assets/shaders/3d_lit.frag"));
    ASSERT_TRUE(shader && shader->GetNativeHandle() != 0)
        << "3d_lit program failed to compile/link";

    uint32_t fbo = 0, color = 0, depth = 0;
    gl.GenFramebuffers(1, &fbo);
    gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
    gl.GenTextures(1, &color);
    gl.BindTexture(GL_TEXTURE_2D, color);
    gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kSize, kSize, 0, GL_RGBA,
                  GL_UNSIGNED_BYTE, nullptr);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                            GL_TEXTURE_2D, color, 0);
    gl.GenRenderbuffers(1, &depth);
    gl.BindRenderbuffer(GL_RENDERBUFFER, depth);
    gl.RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, kSize, kSize);
    gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                               GL_RENDERBUFFER, depth);
    ASSERT_EQ(gl.CheckFramebufferStatus(GL_FRAMEBUFFER),
              static_cast<uint32_t>(GL_FRAMEBUFFER_COMPLETE));

    auto makeCube = [](const char* name, const Engine::Vec3& pos,
                       const Engine::Vec4& col) {
        auto go = std::make_shared<GameObject>(name);
        auto* mc = go->AddComponent<MeshComponent>();
        mc->SetMesh(std::make_shared<Engine::Mesh>(Engine::Mesh::CreateCube(2.0f)));
        mc->m_Color = col;
        go->GetTransform().SetPosition(pos);
        return go;
    };
    // Camera at z=6 looking at origin: near cube center distance 6
    // (sphere radius sqrt(3) -> nearestForward ~4.27), far cube at
    // distance 12 (nearestForward ~10.27), fully behind the near one.
    auto nearCube = makeCube("Near", {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f});
    auto farCube = makeCube("Far", {0.0f, 0.0f, -6.0f}, {0.0f, 1.0f, 0.0f, 1.0f});
    std::vector<GameObject*> objects{nearCube.get(), farCube.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(shader);
    renderer.SetAmbientColor({1.0f, 1.0f, 1.0f});
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    auto drawAndReadCenter = [&]() {
        glfwMakeContextCurrent(window);
        gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl.Viewport(0, 0, kSize, kSize);
        gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        gl.ClearDepth(0.0); // reverse-Z camera: near maps to 1.0
        gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        gl.Enable(GL_DEPTH_TEST);
        gl.DepthFunc(GL_GREATER);
        renderer.Render(objects);
        gl.Finish();
        uint8_t px[4] = {0, 0, 0, 0};
        gl.ReadPixels(kSize / 2, kSize / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
        return std::vector<uint8_t>(px, px + 4);
    };

    // Baseline: no callback -> near (red) cube wins the center pixel.
    ASSERT_FALSE(renderer.HasHiZOcclusionTest());
    const std::vector<uint8_t> baseline = drawAndReadCenter();
    EXPECT_GT(baseline[0], 200) << "baseline center must be red-dominant";
    EXPECT_LT(baseline[1], 80) << "baseline center must be red-dominant";
    EXPECT_EQ(renderer.HiZCulledCount(), 0u);

    // With callback culling only the near cube -> green shows through.
    std::vector<MeshRenderer::HiZOcclusionInput> seen;
    renderer.SetHiZOcclusionTest(
        [&seen](const MeshRenderer::HiZOcclusionInput& in) {
            seen.push_back(in);
            return in.nearestForwardDepth < 7.0f;
        });
    ASSERT_TRUE(renderer.HasHiZOcclusionTest());
    const std::vector<uint8_t> culled = drawAndReadCenter();
    EXPECT_GT(culled[1], 200) << "center must become green after near cull";
    EXPECT_LT(culled[0], 80) << "center must become green after near cull";
    EXPECT_EQ(renderer.HiZCulledCount(), 1u);

    // Callback inputs: both cubes queried, sane geometry.
    ASSERT_GE(seen.size(), 2u) << "both cubes must reach the Hi-Z test";
    float nearNearest = 1e30f, farNearest = -1e30f;
    const MeshRenderer::HiZOcclusionInput* nearIn = nullptr;
    const MeshRenderer::HiZOcclusionInput* farIn = nullptr;
    for (const auto& in : seen) {
        EXPECT_GT(in.nearestForwardDepth, 0.0f);
        EXPECT_LT(in.ndcMinX, in.ndcMaxX);
        EXPECT_LT(in.ndcMinY, in.ndcMaxY);
        if (in.nearestForwardDepth < nearNearest) {
            nearNearest = in.nearestForwardDepth;
            nearIn = &in;
        }
        if (in.nearestForwardDepth > farNearest) {
            farNearest = in.nearestForwardDepth;
            farIn = &in;
        }
    }
    ASSERT_NE(nearIn, nullptr);
    ASSERT_NE(farIn, nullptr);
    EXPECT_NEAR(nearNearest, 6.0f - std::sqrt(3.0f), 0.35f);
    EXPECT_NEAR(farNearest, 12.0f - std::sqrt(3.0f), 0.35f);
    // Near cube's NDC rect strictly contains the far cube's.
    EXPECT_LT(nearIn->ndcMinX, farIn->ndcMinX);
    EXPECT_GT(nearIn->ndcMaxX, farIn->ndcMaxX);
    EXPECT_LT(nearIn->ndcMinY, farIn->ndcMinY);
    EXPECT_GT(nearIn->ndcMaxY, farIn->ndcMaxY);

    // Clearing the callback restores baseline behavior.
    renderer.SetHiZOcclusionTest(nullptr);
    const std::vector<uint8_t> restored = drawAndReadCenter();
    EXPECT_GT(restored[0], 200);
    EXPECT_LT(restored[1], 80);
    EXPECT_EQ(renderer.HiZCulledCount(), 0u);

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &color);
    gl.DeleteRenderbuffers(1, &depth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

} // namespace

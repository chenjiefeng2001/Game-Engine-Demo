// Hi-Z occlusion on the snapshot-packet path (ExtractScene ->
// ExecuteRenderPackets): same two-cube setup as HiZOcclusionPixelTest
// but through packets. The callback must be consulted for rigid
// packets (skinningIndex < 0) and culling the near cube reveals the
// far one at the center pixel.

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include "SkinningPixelRig.h"

#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/RHI/MeshRenderer.h"
#include "Engine/Core/RenderResources/Shader.h"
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

TEST(HiZPacketPixel, CallbackCullsNearPacketAndRevealsFarPacket) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "HiZPacket", nullptr, nullptr);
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
    auto nearCube = makeCube("Near", {0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f, 1.0f});
    auto farCube = makeCube("Far", {0.0f, 0.0f, -6.0f}, {0.0f, 1.0f, 0.0f, 1.0f});
    std::vector<GameObject*> objects{nearCube.get(), farCube.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(shader);
    renderer.SetAmbientColor({1.0f, 1.0f, 1.0f});
    Engine::RHI::MeshSlotMap slots(64);
    renderer.SetMeshSlotMap(&slots);
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    auto drawPacketsCenter = [&]() {
        glfwMakeContextCurrent(window);
        Engine::RHI::SceneExtraction extraction;
        renderer.ExtractScene(objects, extraction);
        EXPECT_EQ(extraction.packets.size(), 2u);
        gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl.Viewport(0, 0, kSize, kSize);
        gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        gl.ClearDepth(0.0); // reverse-Z camera: near maps to 1.0
        gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        gl.Enable(GL_DEPTH_TEST);
        gl.DepthFunc(GL_GREATER);
        renderer.ExecuteRenderPackets(extraction);
        gl.Finish();
        uint8_t px[4] = {0, 0, 0, 0};
        gl.ReadPixels(kSize / 2, kSize / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        return std::vector<uint8_t>(px, px + 4);
    };

    const std::vector<uint8_t> baseline = drawPacketsCenter();
    EXPECT_GT(baseline[0], 200) << "baseline center must be red-dominant";
    EXPECT_LT(baseline[1], 80) << "baseline center must be red-dominant";
    EXPECT_EQ(renderer.HiZCulledCount(), 0u);

    std::vector<float> seenNearest;
    renderer.SetHiZOcclusionTest(
        [&seenNearest](const MeshRenderer::HiZOcclusionInput& in) {
            seenNearest.push_back(in.nearestForwardDepth);
            return in.nearestForwardDepth < 7.0f;
        });
    const std::vector<uint8_t> culled = drawPacketsCenter();
    EXPECT_GT(culled[1], 200) << "center must become green after near cull";
    EXPECT_LT(culled[0], 80) << "center must become green after near cull";
    EXPECT_EQ(renderer.HiZCulledCount(), 1u);
    ASSERT_EQ(seenNearest.size(), 2u) << "both rigid packets must be queried";
    EXPECT_NEAR(seenNearest[0], 6.0f - std::sqrt(3.0f), 0.35f);
    EXPECT_NEAR(seenNearest[1], 12.0f - std::sqrt(3.0f), 0.35f);

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &color);
    gl.DeleteRenderbuffers(1, &depth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

} // namespace

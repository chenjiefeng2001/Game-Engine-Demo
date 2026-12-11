// Rendered view-mode pixel verification: an overbright ambient-only cube
// hard-clips to 255 in Shaded (linear passthrough), while the Rendered
// mode applies exposure + ACES + sRGB so the same surface lands below
// clip with filmic rolloff, and quadrupling exposure still cannot exceed
// the filmic ceiling.

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include "SkinningPixelRig.h"

#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/IGraphicsFactory.h"
#include "Engine/Core/IRenderContext.h"
#include "Engine/Core/RHI/MeshRenderer.h"
#include "Engine/Core/RenderResources/Shader.h"
#include "Engine/Core/Renderer/Mesh.h"
#include "Engine/Core/Renderer/PerspectiveCamera.h"
#include "Engine/Core/ViewMode.h"
#include "Engine/OpenGL/OpenGLContext.h"
#include "Engine/OpenGL/OpenGLGraphicsFactory.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace {

using Engine::GameObject;
using Engine::MeshComponent;
using Engine::MeshRenderer;
using Engine::PerspectiveCamera;

constexpr int kSize = 64;

TEST(RenderedModePixelTest, FilmicModeRollsOffHighlights) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "RenderedPixel", nullptr, nullptr);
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

    uint32_t fbo = 0, fboColor = 0, fboDepth = 0;
    gl.GenFramebuffers(1, &fbo);
    gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
    gl.GenTextures(1, &fboColor);
    gl.BindTexture(GL_TEXTURE_2D, fboColor);
    gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kSize, kSize, 0, GL_RGBA,
                  GL_UNSIGNED_BYTE, nullptr);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                            GL_TEXTURE_2D, fboColor, 0);
    gl.GenRenderbuffers(1, &fboDepth);
    gl.BindRenderbuffer(GL_RENDERBUFFER, fboDepth);
    gl.RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, kSize,
                           kSize);
    gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                               GL_RENDERBUFFER, fboDepth);
    ASSERT_EQ(gl.CheckFramebufferStatus(GL_FRAMEBUFFER),
              static_cast<uint32_t>(GL_FRAMEBUFFER_COMPLETE));
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);

    auto go = std::make_shared<GameObject>("Cube");
    auto* mc = go->AddComponent<MeshComponent>();
    mc->SetMesh(std::make_shared<Engine::Mesh>(Engine::Mesh::CreateCube(2.0f)));
    std::vector<GameObject*> objects{go.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(shader);
    // Overbright ambient-only input (linear value 2.0 at the cube center).
    renderer.SetAmbientColor({2.0f, 2.0f, 2.0f});
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    auto drawCenter = [&](Engine::ViewMode mode, float exposure) {
        glfwMakeContextCurrent(window);
        context->SetViewMode(mode);
        renderer.SetExposure(exposure);
        gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl.Viewport(0, 0, kSize, kSize);
        gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        gl.ClearDepth(0.0); // reverse-Z camera: near maps to 1.0
        gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        gl.Enable(GL_DEPTH_TEST);
        gl.DepthFunc(GL_GREATER);
        renderer.Render(objects);
        gl.Finish();
        std::array<uint8_t, 4> out{0, 0, 0, 0};
        gl.ReadPixels(kSize / 2, kSize / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE,
                      out.data());
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        return out;
    };

    const auto shaded = drawCenter(Engine::ViewMode::Normal, 1.0f);
    const auto rendered1 = drawCenter(Engine::ViewMode::Rendered, 1.0f);
    const auto rendered4 = drawCenter(Engine::ViewMode::Rendered, 4.0f);

    // Shaded passes linear 2.0 straight through and clips at 255.
    EXPECT_EQ(static_cast<int>(shaded[0]), 255);
    // Rendered ACES-compresses the same 2.0 below clip (still bright).
    EXPECT_LT(static_cast<int>(rendered1[0]), 255);
    EXPECT_GT(static_cast<int>(rendered1[0]), 180);
    // Quadrupling exposure brightens but cannot exceed the filmic ceiling.
    EXPECT_GE(static_cast<int>(rendered4[0]), static_cast<int>(rendered1[0]));
    EXPECT_LE(static_cast<int>(rendered4[0]), 255);

    context->SetViewMode(Engine::ViewMode::Normal);
    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &fboColor);
    gl.DeleteRenderbuffers(1, &fboDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

} // namespace

// MSAA resolve verification: a rotated cube rendered into a multisample
// FBO and blitted to a single-sample target must produce partial-coverage
// (intermediate) pixels along its diagonal silhouette edges, where the
// single-sample render is a hard 0/255 step. This exercises the same
// render-target + blit shape Application::ResolveProductionMsaa uses.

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
#include "Engine/OpenGL/OpenGLContext.h"
#include "Engine/OpenGL/OpenGLGraphicsFactory.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace {

using Engine::GameObject;
using Engine::MeshComponent;
using Engine::MeshRenderer;
using Engine::PerspectiveCamera;

constexpr int kSize = 128;

TEST(MsaaResolvePixelTest, MultisampleResolveProducesEdgeCoverage) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "MsaaPixel", nullptr, nullptr);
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

    auto makePlainFbo = [&](uint32_t* fbo, uint32_t* color, uint32_t* depth) {
        gl.GenFramebuffers(1, fbo);
        gl.BindFramebuffer(GL_FRAMEBUFFER, *fbo);
        gl.GenTextures(1, color);
        gl.BindTexture(GL_TEXTURE_2D, *color);
        gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kSize, kSize, 0, GL_RGBA,
                      GL_UNSIGNED_BYTE, nullptr);
        gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                GL_TEXTURE_2D, *color, 0);
        gl.GenRenderbuffers(1, depth);
        gl.BindRenderbuffer(GL_RENDERBUFFER, *depth);
        gl.RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, kSize,
                               kSize);
        gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                                   GL_RENDERBUFFER, *depth);
        const bool ok =
            gl.CheckFramebufferStatus(GL_FRAMEBUFFER) ==
            GL_FRAMEBUFFER_COMPLETE;
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        return ok;
    };

    uint32_t plainFbo = 0, plainColor = 0, plainDepth = 0;
    ASSERT_TRUE(makePlainFbo(&plainFbo, &plainColor, &plainDepth));

    uint32_t msaaFbo = 0, msaaColor = 0, msaaDepth = 0;
    gl.GenRenderbuffers(1, &msaaColor);
    gl.BindRenderbuffer(GL_RENDERBUFFER, msaaColor);
    gl.RenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_RGBA8, kSize,
                                      kSize);
    gl.GenRenderbuffers(1, &msaaDepth);
    gl.BindRenderbuffer(GL_RENDERBUFFER, msaaDepth);
    gl.RenderbufferStorageMultisample(GL_RENDERBUFFER, 4, GL_DEPTH_COMPONENT24,
                                      kSize, kSize);
    gl.GenFramebuffers(1, &msaaFbo);
    gl.BindFramebuffer(GL_FRAMEBUFFER, msaaFbo);
    gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_RENDERBUFFER, msaaColor);
    gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                               GL_RENDERBUFFER, msaaDepth);
    ASSERT_EQ(gl.CheckFramebufferStatus(GL_FRAMEBUFFER),
              static_cast<uint32_t>(GL_FRAMEBUFFER_COMPLETE));
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);

    auto go = std::make_shared<GameObject>("Cube");
    auto* mc = go->AddComponent<MeshComponent>();
    mc->SetMesh(std::make_shared<Engine::Mesh>(Engine::Mesh::CreateCube(2.0f)));
    go->GetTransform().SetRotation(0.5f, 0.8f, 0.35f);
    std::vector<GameObject*> objects{go.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(shader);
    renderer.SetAmbientColor({1.0f, 1.0f, 1.0f});
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    auto drawInto = [&](uint32_t target) {
        glfwMakeContextCurrent(window);
        gl.BindFramebuffer(GL_FRAMEBUFFER, target);
        gl.Viewport(0, 0, kSize, kSize);
        gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        gl.ClearDepth(0.0); // reverse-Z camera: near maps to 1.0
        gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        gl.Enable(GL_DEPTH_TEST);
        gl.DepthFunc(GL_GREATER);
        renderer.Render(objects);
        gl.Finish();
    };
    auto countIntermediate = [&]() {
        std::vector<uint8_t> px((size_t)kSize * kSize * 4);
        gl.ReadPixels(0, 0, kSize, kSize, GL_RGBA, GL_UNSIGNED_BYTE,
                      px.data());
        int intermediate = 0;
        int covered = 0;
        for (size_t i = 0; i + 3 < px.size(); i += 4) {
            if (px[i] > 0 && px[i] < 254) ++intermediate;
            if (px[i] >= 254) ++covered;
        }
        return intermediate + covered * 100000;
    };

    drawInto(plainFbo);
    gl.BindFramebuffer(GL_FRAMEBUFFER, plainFbo);
    const int single = countIntermediate();
    const int singleIntermediate = single % 100000;

    drawInto(msaaFbo);
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER, msaaFbo);
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, plainFbo);
    gl.BlitFramebuffer(0, 0, kSize, kSize, 0, 0, kSize, kSize,
                       GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    gl.BindFramebuffer(GL_FRAMEBUFFER, plainFbo);
    gl.Finish();
    const int resolved = countIntermediate();
    const int msaaIntermediate = resolved % 100000;

    // Fully-covered pixels may only shrink (edge texels becoming partial),
    // and only slightly: the same geometry must resolve to nearly the
    // same silhouette.
    EXPECT_LE(resolved / 100000, single / 100000);
    EXPECT_GT(resolved / 100000, (single / 100000) * 9 / 10)
        << "fully-covered count moved too much across resolve: single="
        << single / 100000 << " msaa=" << resolved / 100000;
    EXPECT_EQ(singleIntermediate, 0)
        << "flat white ambient on black must have no intermediate pixels "
           "without MSAA, got "
        << singleIntermediate;
    EXPECT_GE(msaaIntermediate, 4)
        << "multisample resolve must leave partial-coverage pixels on the "
           "diagonal edges, got "
        << msaaIntermediate;

    gl.DeleteFramebuffers(1, &plainFbo);
    gl.DeleteTextures(1, &plainColor);
    gl.DeleteRenderbuffers(1, &plainDepth);
    gl.DeleteFramebuffers(1, &msaaFbo);
    gl.DeleteRenderbuffers(1, &msaaColor);
    gl.DeleteRenderbuffers(1, &msaaDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

} // namespace

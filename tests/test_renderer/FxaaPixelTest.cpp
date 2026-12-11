// FXAA pixel verification: a rotated cube rendered single-sampled has a
// hard 0/255 silhouette; running the production fxaa.frag fullscreen pass
// over it must introduce partial-coverage pixels along the diagonal edges
// without moving the silhouette measurably.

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

TEST(FxaaPixelTest, FxaaSoftensAliasedEdges) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "FxaaPixel", nullptr, nullptr);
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

    auto litShader = factory->CreateShader(
        Engine::Test::ResolveRepoAssetPath("assets/shaders/3d_lit.vert"),
        Engine::Test::ResolveRepoAssetPath("assets/shaders/3d_lit.frag"));
    auto fxaaShader = factory->CreateShader(
        Engine::Test::ResolveRepoAssetPath(
            "assets/shaders/object_id_highlight.vert"),
        Engine::Test::ResolveRepoAssetPath("assets/shaders/fxaa.frag"));
    ASSERT_TRUE(litShader && litShader->GetNativeHandle() != 0);
    ASSERT_TRUE(fxaaShader && fxaaShader->GetNativeHandle() != 0)
        << "fxaa program failed to compile/link";

    auto makePlainFbo = [&](uint32_t* fbo, uint32_t* color, uint32_t* depth) {
        gl.GenFramebuffers(1, fbo);
        gl.BindFramebuffer(GL_FRAMEBUFFER, *fbo);
        gl.GenTextures(1, color);
        gl.BindTexture(GL_TEXTURE_2D, *color);
        gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kSize, kSize, 0, GL_RGBA,
                      GL_UNSIGNED_BYTE, nullptr);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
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

    uint32_t srcFbo = 0, srcColor = 0, srcDepth = 0;
    uint32_t dstFbo = 0, dstColor = 0, dstDepth = 0;
    ASSERT_TRUE(makePlainFbo(&srcFbo, &srcColor, &srcDepth));
    ASSERT_TRUE(makePlainFbo(&dstFbo, &dstColor, &dstDepth));

    auto go = std::make_shared<GameObject>("Cube");
    auto* mc = go->AddComponent<MeshComponent>();
    mc->SetMesh(std::make_shared<Engine::Mesh>(Engine::Mesh::CreateCube(2.0f)));
    go->GetTransform().SetRotation(0.5f, 0.8f, 0.35f);
    std::vector<GameObject*> objects{go.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(litShader);
    renderer.SetAmbientColor({1.0f, 1.0f, 1.0f});
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    auto countIntermediate = [&](uint32_t fbo) {
        gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
        std::vector<uint8_t> px((size_t)kSize * kSize * 4);
        gl.ReadPixels(0, 0, kSize, kSize, GL_RGBA, GL_UNSIGNED_BYTE,
                      px.data());
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        int intermediate = 0;
        int covered = 0;
        for (size_t i = 0; i + 3 < px.size(); i += 4) {
            if (px[i] > 0 && px[i] < 254) ++intermediate;
            if (px[i] >= 254) ++covered;
        }
        return intermediate + covered * 100000;
    };

    // Single-sampled aliased render into the source target.
    glfwMakeContextCurrent(window);
    gl.BindFramebuffer(GL_FRAMEBUFFER, srcFbo);
    gl.Viewport(0, 0, kSize, kSize);
    gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    gl.ClearDepth(0.0); // reverse-Z camera
    gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    gl.Enable(GL_DEPTH_TEST);
    gl.DepthFunc(GL_GREATER);
    renderer.Render(objects);
    gl.Finish();
    const int before = countIntermediate(srcFbo);

    // FXAA fullscreen pass src -> dst (mirrors production uniforms/state).
    uint32_t vao = 0;
    gl.GenVertexArrays(1, &vao);
    gl.BindFramebuffer(GL_FRAMEBUFFER, dstFbo);
    gl.Viewport(0, 0, kSize, kSize);
    gl.Disable(GL_BLEND);
    gl.Disable(GL_DEPTH_TEST);
    gl.DepthMask(GL_FALSE);
    fxaaShader->Bind();
    gl.ActiveTexture(GL_TEXTURE0);
    gl.BindTexture(GL_TEXTURE_2D, srcColor);
    fxaaShader->SetInt("u_Source", 0);
    const float texel[2] = {1.0f / kSize, 1.0f / kSize};
    fxaaShader->SetVec2("u_TexelSize", texel);
    gl.BindVertexArray(vao);
    gl.DrawArrays(GL_TRIANGLES, 0, 3);
    gl.BindVertexArray(0);
    fxaaShader->Unbind();
    gl.BindTexture(GL_TEXTURE_2D, 0);
    gl.DepthMask(GL_TRUE);
    gl.Finish();
    const int after = countIntermediate(dstFbo);

    EXPECT_EQ(before % 100000, 0)
        << "flat white ambient must alias with no intermediates, got "
        << before % 100000;
    EXPECT_GE(after % 100000, 4)
        << "FXAA must leave partial-coverage pixels on diagonal edges, got "
        << after % 100000;
    EXPECT_GT(after / 100000, (before / 100000) * 9 / 10)
        << "FXAA must not erode the silhouette";

    gl.DeleteVertexArrays(1, &vao);
    gl.DeleteFramebuffers(1, &srcFbo);
    gl.DeleteTextures(1, &srcColor);
    gl.DeleteRenderbuffers(1, &srcDepth);
    gl.DeleteFramebuffers(1, &dstFbo);
    gl.DeleteTextures(1, &dstColor);
    gl.DeleteRenderbuffers(1, &dstDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

} // namespace

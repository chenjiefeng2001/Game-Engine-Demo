// ExtractScene -> ExecuteRenderPackets pixel verification for light-probe
// sampling. The extraction path used to emit Invalid mesh handles for every
// packet (so execution skipped everything); it now registers meshes into
// the slot map on first extraction. This test drives the real GL path with
// the production 3d_lit shader: a cube lit only by ambient must brighten
// toward the probe color when a baked probe covers its position.

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include "SkinningPixelRig.h"

#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/IGraphicsFactory.h"
#include "Engine/Core/IRenderContext.h"
#include "Engine/Core/RHI/Handle.h"
#include "Engine/Core/RHI/MeshRenderer.h"
#include "Engine/Core/RenderResources/Shader.h"
#include "Engine/Core/Renderer/Mesh.h"
#include "Engine/Core/Renderer/PerspectiveCamera.h"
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

TEST(ExtractSceneProbePixelTest, ProbeBrightensExtractedPackets) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "ExtractProbePixel", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        GTEST_SKIP() << "GL 4.6 context unavailable; pixel test did not run";
    }
    glfwMakeContextCurrent(window);

    // Destroy the GL context only after every GL-owning local (factory,
    // context, shader, renderer) is gone: deleting VAOs/buffers through a
    // destroyed context crashes inside the driver's dispatch table on Mesa.
    struct WindowGuard {
        GLFWwindow* window;
        ~WindowGuard() {
            glfwDestroyWindow(window);
            glfwTerminate();
        }
    } windowGuard{window};

    std::unique_ptr<Engine::OpenGLGraphicsFactory> factory =
        std::make_unique<Engine::OpenGLGraphicsFactory>();
    std::unique_ptr<Engine::IRenderContext> context =
        factory->CreateRenderContext(static_cast<void*>(window));
    if (!context) {
        GTEST_SKIP() << "CreateRenderContext returned null; pixel test skipped";
    }
    // Factory ctor destroyed its own loader context; re-current ours, then
    // size the context (before OnResize the viewport/readback are 0x0).
    glfwMakeContextCurrent(window);
    context->Init();
    context->OnResize(kSize, kSize);

    GladGLContext& gl =
        static_cast<Engine::OpenGLContext&>(*context).GetGL();

    const std::string vertPath =
        Engine::Test::ResolveRepoAssetPath("assets/shaders/3d_lit.vert");
    const std::string fragPath =
        Engine::Test::ResolveRepoAssetPath("assets/shaders/3d_lit.frag");
    auto shader = factory->CreateShader(vertPath, fragPath);
    ASSERT_TRUE(shader != nullptr) << "CreateShader null for " << vertPath;
    ASSERT_NE(shader->GetNativeHandle(), 0u)
        << "3d_lit program failed to compile/link (" << vertPath << ")";

    // Private FBO (window framebuffer 0 readback is uninitialized memory).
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

    // Constant-color probe atlas (3x2 tiles of 128px, all tiles reddish).
    uint32_t probeTex = 0;
    {
        std::vector<uint8_t> pixels(384 * 256 * 4);
        for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
            pixels[i] = 255;
            pixels[i + 1] = 60;
            pixels[i + 2] = 60;
            pixels[i + 3] = 255;
        }
        gl.GenTextures(1, &probeTex);
        gl.BindTexture(GL_TEXTURE_2D, probeTex);
        gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 384, 256, 0, GL_RGBA,
                      GL_UNSIGNED_BYTE, pixels.data());
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        gl.BindTexture(GL_TEXTURE_2D, 0);
    }

    auto cube = std::make_shared<Engine::Mesh>(Engine::Mesh::CreateCube(2.0f));
    auto go = std::make_shared<GameObject>("Cube");
    auto* mc = go->AddComponent<MeshComponent>();
    mc->SetMesh(cube);
    std::vector<GameObject*> objects{go.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(shader);
    Engine::RHI::MeshSlotMap slots(64);
    renderer.SetMeshSlotMap(&slots);
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 5});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    bool sawValidPacket = false;
    auto drawCenter = [&]() -> std::array<uint8_t, 4> {
        glfwMakeContextCurrent(window);
        Engine::RHI::SceneExtraction extraction;
        renderer.ExtractScene(objects, extraction);
        EXPECT_EQ(extraction.packets.size(), 1u);
        if (!extraction.packets.empty()) {
            EXPECT_TRUE(extraction.packets[0].meshHandle.IsValid());
            sawValidPacket = sawValidPacket ||
                             extraction.packets[0].meshHandle.IsValid();
        }
        gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl.Viewport(0, 0, kSize, kSize);
        gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        gl.ClearDepth(0.0); // engine reverse-Z
        gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        gl.Enable(GL_DEPTH_TEST);
        renderer.ExecuteRenderPackets(extraction);
        gl.Finish();
        std::array<uint8_t, 4> px{0, 0, 0, 0};
        gl.ReadPixels(kSize / 2, kSize / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE,
                      px.data());
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        return px;
    };

    renderer.SetLightProbes({});
    const auto without = drawCenter();
    renderer.SetLightProbes(
        {{Engine::Vec3{0, 0, 0}, 10.0f, probeTex}});
    const auto with = drawCenter();

    EXPECT_TRUE(sawValidPacket);
    // Baseline is ambient-only (dim blue-grey); the probe must add a clear
    // red lift at the cube center.
    EXPECT_GT(static_cast<int>(with[0]),
              static_cast<int>(without[0]) + 25)
        << "without=" << static_cast<int>(without[0]) << ","
        << static_cast<int>(without[1]) << "," << static_cast<int>(without[2])
        << " with=" << static_cast<int>(with[0]) << ","
        << static_cast<int>(with[1]) << "," << static_cast<int>(with[2]);

    gl.DeleteTextures(1, &probeTex);
    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &fboColor);
    gl.DeleteRenderbuffers(1, &fboDepth);
}

} // namespace

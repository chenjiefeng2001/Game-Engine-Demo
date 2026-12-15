// Hi-Z end-to-end (real pyramid + real query math + real renderer):
// frame 1 renders a near red cube occluding a far green cube; the
// pyramid is built from frame 1's depth texture (reverse-Z camera,
// linearized via invProj). Frame 2 renders with the production
// callback shape (HiZPyramid::QueryOccluded): the far cube alone
// must be culled (center = clear color), while with both cubes the
// near cube stays visible and the far cube reports occluded.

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
#include "Engine/Rendering/HiZPyramid.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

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
using Engine::Rendering::HiZPyramid;

constexpr int kSize = 128;

TEST(HiZEndToEndPixel, RealPyramidCullsFarCubeNextFrame) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "HiZEndToEnd", nullptr, nullptr);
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

    uint32_t fbo = 0, colorTex = 0, depthTex = 0;
    gl.GenFramebuffers(1, &fbo);
    gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
    gl.GenTextures(1, &colorTex);
    gl.BindTexture(GL_TEXTURE_2D, colorTex);
    gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kSize, kSize, 0, GL_RGBA,
                  GL_UNSIGNED_BYTE, nullptr);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                            GL_TEXTURE_2D, colorTex, 0);
    gl.GenTextures(1, &depthTex);
    gl.BindTexture(GL_TEXTURE_2D, depthTex);
    gl.TexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32F, kSize, kSize, 0,
                  GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                            GL_TEXTURE_2D, depthTex, 0);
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

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(shader);
    renderer.SetAmbientColor({1.0f, 1.0f, 1.0f});
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    auto drawCenter = [&](const std::vector<GameObject*>& objects) {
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
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        return std::vector<uint8_t>(px, px + 4);
    };

    // Frame 1: both cubes, no callback. Center is red (near wins).
    const std::vector<uint8_t> frame1 =
        drawCenter({nearCube.get(), farCube.get()});
    ASSERT_GT(frame1[0], 200) << "frame1 center must be red-dominant";
    ASSERT_LT(frame1[1], 80) << "frame1 center must be red-dominant";

    // Build the pyramid from frame 1's depth (previous-frame data,
    // exactly like the Application wiring).
    HiZPyramid pyramid(gl);
    const glm::mat4 proj = glm::make_mat4(camera.GetProjectionMatrix().Data());
    const glm::mat4 invProj = glm::inverse(proj);
    // PerspectiveCamera is ZO-swapped reverse-Z: its clear-depth
    // background texels reconstruct outside the matrix range; the
    // component clamps those to effectively infinite forward depth.
    ASSERT_TRUE(pyramid.BuildFromDepthTexture(depthTex, kSize, kSize,
                                              glm::value_ptr(invProj)));
    ASSERT_TRUE(pyramid.IsReady());

    // Control: far cube alone without callback -> green visible.
    const std::vector<uint8_t> farOnly =
        drawCenter({farCube.get()});
    ASSERT_GT(farOnly[1], 200) << "control: far cube alone must be green";
    ASSERT_LT(farOnly[0], 80) << "control: far cube alone must be green";

    // Frame 2 with the real query callback: far cube must be culled,
    // leaving the clear color at the center.
    std::vector<MeshRenderer::HiZOcclusionInput> seen;
    renderer.SetHiZOcclusionTest(
        [&pyramid, &seen](const MeshRenderer::HiZOcclusionInput& in) {
            seen.push_back(in);
            return pyramid.QueryOccluded(in.nearestForwardDepth, in.ndcMinX,
                                         in.ndcMinY, in.ndcMaxX, in.ndcMaxY);
        });
    const std::vector<uint8_t> culled = drawCenter({farCube.get()});
    EXPECT_LT(culled[0], 80) << "far cube must be Hi-Z culled (no red)";
    EXPECT_LT(culled[1], 80) << "far cube must be Hi-Z culled (no green)";
    ASSERT_EQ(seen.size(), 1u);
    EXPECT_TRUE(pyramid.QueryOccluded(seen[0].nearestForwardDepth,
                                      seen[0].ndcMinX, seen[0].ndcMinY,
                                      seen[0].ndcMaxX, seen[0].ndcMaxY))
        << "far cube input must classify occluded against frame-1 pyramid";

    // Both cubes with real callback: near stays visible (center red),
    // far still classified occluded when queried directly.
    seen.clear();
    const std::vector<uint8_t> both =
        drawCenter({nearCube.get(), farCube.get()});
    EXPECT_GT(both[0], 200) << "near cube must stay visible";
    EXPECT_LT(both[1], 80) << "near cube must stay visible";
    ASSERT_EQ(seen.size(), 2u);
    // seen[0] is the near cube (objects order): its nearest forward
    // depth is in front of the frame-1 surface it produced itself.
    EXPECT_FALSE(pyramid.QueryOccluded(seen[0].nearestForwardDepth,
                                       seen[0].ndcMinX, seen[0].ndcMinY,
                                       seen[0].ndcMaxX, seen[0].ndcMaxY));
    EXPECT_TRUE(pyramid.QueryOccluded(seen[1].nearestForwardDepth,
                                      seen[1].ndcMinX, seen[1].ndcMinY,
                                      seen[1].ndcMaxX, seen[1].ndcMaxY));

    renderer.SetHiZOcclusionTest(nullptr);
    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &colorTex);
    gl.DeleteTextures(1, &depthTex);
    glfwDestroyWindow(window);
    glfwTerminate();
}

} // namespace

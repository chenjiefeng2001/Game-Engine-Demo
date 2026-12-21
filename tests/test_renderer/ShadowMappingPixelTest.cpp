// Shadow-mapping pixel verification for the production 3D path: the
// MeshRenderer shadow stack (CSM math + RenderShadowPass + PCF in
// 3d_lit.frag) existed but was never wired in Application. This test drives
// it end to end on real GL: a ground receiver must darken where the
// occluder's shadow lands when shadows are enabled, and match the
// unshadowed render when they are off.
//
// Depth convention: PerspectiveCamera is reverse-Z (near -> 1.0), so the
// main pass pairs ClearDepth(0) with DepthFunc(GREATER). The shadow depth
// pass is ordinary forward shadow mapping (LESS, clear 1.0) into its own
// FBO; the two conventions are independent.

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include <cmath>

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
#include "Engine/Rendering/GLShadowMapper.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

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

constexpr int kSize = 128;

std::shared_ptr<GameObject> BoxAt(const char* name, const Engine::Vec3& pos,
                                  float scaleX, float scaleY, float scaleZ) {
    auto go = std::make_shared<GameObject>(name);
    auto* mc = go->AddComponent<MeshComponent>();
    mc->SetMesh(std::make_shared<Engine::Mesh>(Engine::Mesh::CreateCube(1.0f)));
    go->GetTransform().SetPosition(pos);
    go->GetTransform().SetScale(Engine::Vec3(scaleX, scaleY, scaleZ));
    return go;
}

TEST(ShadowMappingPixelTest, OccluderShadowDarkensReceiver) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "ShadowPixel", nullptr, nullptr);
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
    auto depthShader = factory->CreateShader(
        Engine::Test::ResolveRepoAssetPath("assets/shaders/depth_only.vert"),
        Engine::Test::ResolveRepoAssetPath("assets/shaders/depth_only.frag"));
    ASSERT_TRUE(litShader && litShader->GetNativeHandle() != 0)
        << "3d_lit program failed to compile/link";
    ASSERT_TRUE(depthShader && depthShader->GetNativeHandle() != 0)
        << "depth_only program failed to compile/link";

    // Main target FBO (private, so readback is initialized memory).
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

    auto ground = BoxAt("Ground", {0, -0.1f, 0}, 24.0f, 0.2f, 24.0f);
    auto occluder = BoxAt("Occluder", {0.6f, 1.2f, 0.6f}, 1.2f, 1.2f, 1.2f);
    std::vector<GameObject*> objects{ground.get(), occluder.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(litShader);
    renderer.SetDepthShader(depthShader);
    renderer.SetAmbientColor({0.30f, 0.30f, 0.40f});
    // Close, strong light: CalcLight attenuates 1/(1+0.07d+0.03d^2), so the
    // production (5,10,5) intensity-1 light would leave the shadow delta
    // below one pixel step at this scale.
    renderer.AddLight({{2.5f, 5.0f, 2.5f}, {1.0f, 1.0f, 1.0f}, 3.0f});

    Engine::Rendering::GLShadowMapper mapper(gl);
    Engine::Rendering::ShadowMapperConfig config;
    config.shadowMapSize = 2048;
    config.numCascades = 1;
    config.lightDir =
        Engine::Vec3::Normalize(Engine::Vec3(2.5f, 5.0f, 2.5f));
    config.lightPos = {2.5f, 5.0f, 2.5f};
    ASSERT_TRUE(mapper.InitializeGL(config));
    ASSERT_TRUE(mapper.IsValid());
    ASSERT_NE(mapper.GetGLTextureName(), 0u);
    renderer.SetShadowMapper(&mapper);

    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({6.0f, 6.0f, 8.0f});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    // Ground sample inside the occluder's cast-shadow footprint (the ray
    // from the light through (0.7,0,0.7) passes through the occluder box)
    // yet visible from the camera, passing under its front-bottom edge.
    // The footprint center (0,0,0) itself is hidden behind the occluder.
    const glm::vec3 shadowPoint(0.7f, 0.01f, 0.7f);
    const glm::mat4 view = glm::make_mat4(camera.GetViewMatrix().Data());
    const glm::mat4 proj = glm::make_mat4(camera.GetProjectionMatrix().Data());
    const glm::vec4 clip = proj * view * glm::vec4(shadowPoint, 1.0f);
    ASSERT_GT(clip.w, 0.0f);
    const glm::vec3 ndc = glm::vec3(clip) / clip.w;
    const int px = static_cast<int>((ndc.x * 0.5f + 0.5f) * (kSize - 1));
    const int py = static_cast<int>((ndc.y * 0.5f + 0.5f) * (kSize - 1));

    auto draw = [&](bool shadowsEnabled) {
        glfwMakeContextCurrent(window);
        renderer.SetShadowEnabled(shadowsEnabled);
        if (shadowsEnabled) {
            mapper.UpdateForFrame(camera.GetViewMatrix(),
                                  camera.GetProjectionMatrix(),
                                  camera.GetPosition(), camera.GetNear(),
                                  camera.GetFar());
            GLint savedFbo = 0;
            gl.GetIntegerv(GL_FRAMEBUFFER_BINDING, &savedFbo);
            gl.BindFramebuffer(GL_FRAMEBUFFER, mapper.GetFbo());
            gl.Viewport(0, 0, 2048, 2048);
            gl.ClearDepth(1.0);
            gl.Enable(GL_DEPTH_TEST);
            gl.DepthFunc(GL_LESS);
            gl.Clear(GL_DEPTH_BUFFER_BIT);
            renderer.RenderShadowPass(objects);
            gl.BindFramebuffer(GL_FRAMEBUFFER, savedFbo);
        }
        gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl.Viewport(0, 0, kSize, kSize);
        gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        gl.ClearDepth(0.0); // reverse-Z: near maps to 1.0
        gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        gl.Enable(GL_DEPTH_TEST);
        gl.DepthFunc(GL_GREATER);
        renderer.Render(objects);
        gl.Finish();
        std::array<uint8_t, 4> out{0, 0, 0, 0};
        gl.ReadPixels(px, py, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        return out;
    };

    const auto lit = draw(false);
    const auto shaded = draw(true);
    EXPECT_GT(static_cast<int>(lit[0]), 40)
        << "unshadowed receiver pixel unexpectedly dark (" << (int)lit[0]
        << "); projection or lighting setup is off";
    EXPECT_LT(static_cast<int>(shaded[0]), static_cast<int>(lit[0]) - 20)
        << "shadowed=" << (int)shaded[0] << " lit=" << (int)lit[0]
        << " at pixel (" << px << "," << py << ")";

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &fboColor);
    gl.DeleteRenderbuffers(1, &fboDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

// With a 4-cascade mapper the receiver point below sits ~24m from the
// camera: beyond the first three split depths (lambda 0.95 splits over
// [0.1, 100] ~= 1.8 / 5.5 / 20.6), so its shadow must come from the
// last cascade layer. An implementation that only fills layer 0 would
// sample a cleared (depth 1.0) layer and leave the point lit.
TEST(ShadowMappingPixelTest, FarCascadeLayerShadowsReceiver) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "ShadowCsmPixel", nullptr, nullptr);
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
    auto depthShader = factory->CreateShader(
        Engine::Test::ResolveRepoAssetPath("assets/shaders/depth_only.vert"),
        Engine::Test::ResolveRepoAssetPath("assets/shaders/depth_only.frag"));
    ASSERT_TRUE(litShader && litShader->GetNativeHandle() != 0)
        << "3d_lit program failed to compile/link";
    ASSERT_TRUE(depthShader && depthShader->GetNativeHandle() != 0)
        << "depth_only program failed to compile/link";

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

    auto ground = BoxAt("Ground", {0, -0.1f, 0}, 24.0f, 0.2f, 24.0f);
    auto occluder = BoxAt("Occluder", {0.6f, 1.2f, 0.6f}, 1.2f, 1.2f, 1.2f);
    std::vector<GameObject*> objects{ground.get(), occluder.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(litShader);
    renderer.SetDepthShader(depthShader);
    renderer.SetAmbientColor({0.30f, 0.30f, 0.40f});
    renderer.AddLight({{2.5f, 5.0f, 2.5f}, {1.0f, 1.0f, 1.0f}, 3.0f});

    Engine::Rendering::GLShadowMapper mapper(gl);
    Engine::Rendering::ShadowMapperConfig config;
    config.shadowMapSize = 2048;
    config.numCascades = 4;
    config.lightDir =
        Engine::Vec3::Normalize(Engine::Vec3(2.5f, 5.0f, 2.5f));
    config.lightPos = {2.5f, 5.0f, 2.5f};
    ASSERT_TRUE(mapper.InitializeGL(config));
    ASSERT_TRUE(mapper.IsValid());
    EXPECT_EQ(mapper.GetCascadeCount(), 4u);
    renderer.SetShadowMapper(&mapper);

    // Same view direction as the single-cascade test, twice the
    // distance: the sample point lands in the far cascade's range.
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({12.0f, 12.0f, 16.0f});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    const glm::vec3 shadowPoint(0.7f, 0.01f, 0.7f);
    const glm::mat4 view = glm::make_mat4(camera.GetViewMatrix().Data());
    const glm::mat4 proj = glm::make_mat4(camera.GetProjectionMatrix().Data());
    const glm::vec4 clip = proj * view * glm::vec4(shadowPoint, 1.0f);
    ASSERT_GT(clip.w, 0.0f);
    const glm::vec3 ndc = glm::vec3(clip) / clip.w;
    const int px = static_cast<int>((ndc.x * 0.5f + 0.5f) * (kSize - 1));
    const int py = static_cast<int>((ndc.y * 0.5f + 0.5f) * (kSize - 1));

    auto draw = [&](bool shadowsEnabled) {
        glfwMakeContextCurrent(window);
        renderer.SetShadowEnabled(shadowsEnabled);
        if (shadowsEnabled) {
            mapper.UpdateForFrame(camera.GetViewMatrix(),
                                  camera.GetProjectionMatrix(),
                                  camera.GetPosition(), camera.GetNear(),
                                  camera.GetFar());
            GLint savedFbo = 0;
            gl.GetIntegerv(GL_FRAMEBUFFER_BINDING, &savedFbo);
            gl.BindFramebuffer(GL_FRAMEBUFFER, mapper.GetFbo());
            gl.Viewport(0, 0, 2048, 2048);
            gl.ClearDepth(1.0);
            gl.Enable(GL_DEPTH_TEST);
            gl.DepthFunc(GL_LESS);
            gl.Clear(GL_DEPTH_BUFFER_BIT);
            renderer.RenderShadowPass(objects);
            gl.BindFramebuffer(GL_FRAMEBUFFER, savedFbo);
        }
        gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl.Viewport(0, 0, kSize, kSize);
        gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        gl.ClearDepth(0.0);
        gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        gl.Enable(GL_DEPTH_TEST);
        gl.DepthFunc(GL_GREATER);
        renderer.Render(objects);
        gl.Finish();
        std::array<uint8_t, 4> out{0, 0, 0, 0};
        gl.ReadPixels(px, py, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        return out;
    };

    const auto lit = draw(false);
    const auto shaded = draw(true);
    EXPECT_GT(static_cast<int>(lit[0]), 40)
        << "unshadowed receiver pixel unexpectedly dark (" << (int)lit[0]
        << "); projection or lighting setup is off";
    EXPECT_LT(static_cast<int>(shaded[0]), static_cast<int>(lit[0]) - 20)
        << "far-cascade shadowed=" << (int)shaded[0]
        << " lit=" << (int)lit[0] << " at pixel (" << px << "," << py << ")";

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &fboColor);
    gl.DeleteRenderbuffers(1, &fboDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

// Per-cascade caster culling: a rigid caster far outside every
// cascade frustum must not be drawn into any layer (draw-count
// proof), while the near occluder still casts (pixel proof).
TEST(ShadowMappingPixelTest, CascadesCullOutsideCasters) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "ShadowCull", nullptr, nullptr);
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
    Engine::OpenGLContext& rendererContext =
        static_cast<Engine::OpenGLContext&>(*context);

    auto litShader = factory->CreateShader(
        Engine::Test::ResolveRepoAssetPath("assets/shaders/3d_lit.vert"),
        Engine::Test::ResolveRepoAssetPath("assets/shaders/3d_lit.frag"));
    auto depthShader = factory->CreateShader(
        Engine::Test::ResolveRepoAssetPath("assets/shaders/depth_only.vert"),
        Engine::Test::ResolveRepoAssetPath("assets/shaders/depth_only.frag"));
    ASSERT_TRUE(litShader && litShader->GetNativeHandle() != 0)
        << "3d_lit program failed to compile/link";
    ASSERT_TRUE(depthShader && depthShader->GetNativeHandle() != 0)
        << "depth_only program failed to compile/link";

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

    auto ground = BoxAt("Ground", {0, -0.1f, 0}, 24.0f, 0.2f, 24.0f);
    auto occluder = BoxAt("Occluder", {0.6f, 1.2f, 0.6f}, 1.2f, 1.2f, 1.2f);
    auto farCaster = BoxAt("FarCaster", {200.0f, 0.0f, 200.0f}, 1.0f, 1.0f, 1.0f);
    std::vector<GameObject*> objects{ground.get(), occluder.get(),
                                     farCaster.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(litShader);
    renderer.SetDepthShader(depthShader);
    renderer.SetAmbientColor({0.30f, 0.30f, 0.40f});
    renderer.AddLight({{2.5f, 5.0f, 2.5f}, {1.0f, 1.0f, 1.0f}, 3.0f});

    Engine::Rendering::GLShadowMapper mapper(gl);
    Engine::Rendering::ShadowMapperConfig config;
    config.shadowMapSize = 2048;
    config.numCascades = 4;
    config.lightDir =
        Engine::Vec3::Normalize(Engine::Vec3(2.5f, 5.0f, 2.5f));
    config.lightPos = {2.5f, 5.0f, 2.5f};
    ASSERT_TRUE(mapper.InitializeGL(config));
    renderer.SetShadowMapper(&mapper);

    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({6.0f, 6.0f, 8.0f});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    const glm::vec3 shadowPoint(0.7f, 0.01f, 0.7f);
    const glm::mat4 view = glm::make_mat4(camera.GetViewMatrix().Data());
    const glm::mat4 proj = glm::make_mat4(camera.GetProjectionMatrix().Data());
    const glm::vec4 clip = proj * view * glm::vec4(shadowPoint, 1.0f);
    ASSERT_GT(clip.w, 0.0f);
    const glm::vec3 ndc = glm::vec3(clip) / clip.w;
    const int px = static_cast<int>((ndc.x * 0.5f + 0.5f) * (kSize - 1));
    const int py = static_cast<int>((ndc.y * 0.5f + 0.5f) * (kSize - 1));

    const auto runShadowPass = [&](const std::vector<GameObject*>& casters) {
        glfwMakeContextCurrent(window);
        mapper.UpdateForFrame(camera.GetViewMatrix(),
                              camera.GetProjectionMatrix(),
                              camera.GetPosition(), camera.GetNear(),
                              camera.GetFar());
        GLint savedFbo = 0;
        gl.GetIntegerv(GL_FRAMEBUFFER_BINDING, &savedFbo);
        gl.BindFramebuffer(GL_FRAMEBUFFER, mapper.GetFbo());
        gl.Viewport(0, 0, 2048, 2048);
        gl.ClearDepth(1.0);
        gl.Enable(GL_DEPTH_TEST);
        gl.DepthFunc(GL_LESS);
        gl.Clear(GL_DEPTH_BUFFER_BIT);
        rendererContext.GetAndResetDrawCallCount();
        renderer.RenderShadowPass(casters);
        gl.BindFramebuffer(GL_FRAMEBUFFER, savedFbo);
        return rendererContext.GetAndResetDrawCallCount();
    };

    // Without culling this scene draws 3 casters x 4 cascades = 12.
    const uint32_t allDraws = runShadowPass(objects);
    EXPECT_LT(allDraws, 12u)
        << "far caster must be culled from every cascade, draws="
        << allDraws;
    // Ground intersects every cascade slice and the occluder its own:
    // at least 5 draws must remain (no over-culling).
    EXPECT_GE(allDraws, 5u) << "near casters were over-culled, draws="
                            << allDraws;

    // The far caster alone contributes nothing.
    const std::vector<GameObject*> farScene{farCaster.get()};
    EXPECT_EQ(runShadowPass(farScene), 0u);

    // Re-run the full shadow pass so the textured layers are current,
    // then prove the near occluder still shadows the receiver pixel.
    (void)runShadowPass(objects);
    const auto drawMain = [&](bool shadowsEnabled) {
        glfwMakeContextCurrent(window);
        renderer.SetShadowEnabled(shadowsEnabled);
        gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl.Viewport(0, 0, kSize, kSize);
        gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        gl.ClearDepth(0.0);
        gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        gl.Enable(GL_DEPTH_TEST);
        gl.DepthFunc(GL_GREATER);
        renderer.Render(objects);
        gl.Finish();
        std::array<uint8_t, 4> out{0, 0, 0, 0};
        gl.ReadPixels(px, py, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        return out;
    };
    const auto lit = drawMain(false);
    const auto shaded = drawMain(true);
    EXPECT_GT(static_cast<int>(lit[0]), 40)
        << "unshadowed receiver pixel unexpectedly dark (" << (int)lit[0]
        << ")";
    EXPECT_LT(static_cast<int>(shaded[0]), static_cast<int>(lit[0]) - 20)
        << "near occluder must still cast after culling: shaded="
        << (int)shaded[0] << " lit=" << (int)lit[0];

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &fboColor);
    gl.DeleteRenderbuffers(1, &fboDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

// Pure-math coverage clamp: cascade splits span [near, effFar] with
// effFar = min(camera far, shadow distance) when a distance is set.
TEST(CSMShadowMathTest, ShadowDistanceClampsSplits) {
    using namespace Engine::Rendering;
    CSMShadowMapper math;
    math.SetCascadeCount(4);
    math.SetSplitLambda(0.95f);
    Engine::Mat4 identity;
    identity.Identity();
    math.SetCamera(identity, identity, 0.1f, 100.0f);
    math.SetLight(Engine::Vec3(0.0f, -1.0f, 0.0f),
                  Engine::Vec3(0.0f, 50.0f, 0.0f));
    const Engine::Vec3 origin(0.0f, 0.0f, 0.0f);

    math.SetShadowDistance(0.0f);
    math.CalculateCascades(origin);
    EXPECT_FLOAT_EQ(math.GetCSMData().cascades[3].splitDepth, 100.0f);

    math.SetShadowDistance(40.0f);
    math.CalculateCascades(origin);
    const CSMUBOData& clamped = math.GetCSMData();
    EXPECT_FLOAT_EQ(clamped.cascades[3].splitDepth, 40.0f);
    EXPECT_LT(clamped.cascades[0].splitDepth,
              clamped.cascades[1].splitDepth);
    EXPECT_LT(clamped.cascades[1].splitDepth,
              clamped.cascades[2].splitDepth);
    EXPECT_LT(clamped.cascades[2].splitDepth,
              clamped.cascades[3].splitDepth);

    // Distance beyond the far plane: the far plane wins.
    math.SetShadowDistance(400.0f);
    math.CalculateCascades(origin);
    EXPECT_FLOAT_EQ(math.GetCSMData().cascades[3].splitDepth, 100.0f);

    // Degenerate distance at/below near: splits stay finite.
    math.SetShadowDistance(0.05f);
    math.CalculateCascades(origin);
    for (uint32_t i = 0; i < 4; ++i)
        EXPECT_TRUE(std::isfinite(
            math.GetCSMData().cascades[i].splitDepth));
}

// Main-pass frustum culling: rigid cubes behind the camera or beyond
// the far plane must not be drawn; the visible cube draws exactly
// once and stays lit.
TEST(ShadowMappingPixelTest, MainPassCullsOutsideFrustum) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "FrustumCull", nullptr, nullptr);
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
    Engine::OpenGLContext& rendererContext =
        static_cast<Engine::OpenGLContext&>(*context);

    auto litShader = factory->CreateShader(
        Engine::Test::ResolveRepoAssetPath("assets/shaders/3d_lit.vert"),
        Engine::Test::ResolveRepoAssetPath("assets/shaders/3d_lit.frag"));
    ASSERT_TRUE(litShader && litShader->GetNativeHandle() != 0)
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

    auto visible = BoxAt("Visible", {0, 0, 0}, 2.0f, 2.0f, 2.0f);
    // On the view axis extended behind the camera at (6,6,8).
    auto behind = BoxAt("Behind", {12.0f, 12.0f, 16.0f}, 1.0f, 1.0f, 1.0f);
    // ~500m along the view-forward axis: beyond the 100m far plane.
    auto beyondFar =
        BoxAt("BeyondFar", {-250.0f, -250.0f, -340.0f}, 10.0f, 10.0f, 10.0f);
    std::vector<GameObject*> objects{visible.get(), behind.get(),
                                     beyondFar.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(litShader);
    renderer.SetAmbientColor({0.30f, 0.30f, 0.40f});
    renderer.AddLight({{2.5f, 5.0f, 2.5f}, {1.0f, 1.0f, 1.0f}, 3.0f});
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({6.0f, 6.0f, 8.0f});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    glfwMakeContextCurrent(window);
    gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
    gl.Viewport(0, 0, kSize, kSize);
    gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    gl.ClearDepth(0.0);
    gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    gl.Enable(GL_DEPTH_TEST);
    gl.DepthFunc(GL_GREATER);
    rendererContext.GetAndResetDrawCallCount();
    renderer.Render(objects);
    gl.Finish();
    const uint32_t draws = rendererContext.GetAndResetDrawCallCount();
    EXPECT_EQ(draws, 1u)
        << "only the visible cube may draw (behind/far culled), draws="
        << draws;

    const glm::mat4 view = glm::make_mat4(camera.GetViewMatrix().Data());
    const glm::mat4 proj = glm::make_mat4(camera.GetProjectionMatrix().Data());
    const glm::vec4 clip = proj * view * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    ASSERT_GT(clip.w, 0.0f);
    const glm::vec3 ndc = glm::vec3(clip) / clip.w;
    const int px = static_cast<int>((ndc.x * 0.5f + 0.5f) * (kSize - 1));
    const int py = static_cast<int>((ndc.y * 0.5f + 0.5f) * (kSize - 1));
    std::array<uint8_t, 4> center{0, 0, 0, 0};
    gl.ReadPixels(px, py, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, center.data());
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    EXPECT_GT(static_cast<int>(center[0]), 40)
        << "visible cube center must stay lit, got " << (int)center[0];

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &fboColor);
    gl.DeleteRenderbuffers(1, &fboDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

} // namespace

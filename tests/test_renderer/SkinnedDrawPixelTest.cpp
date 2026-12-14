// Skinned production draw verification (S3): MeshRenderer::Render must
// deform a SkinningComponent's mesh in the vertex shader. A triangle fully
// weighted to the root bone is rendered at bind pose and after
// ScrubTo(1.0) moves the root +2.5Y: the bind center pixel must be lit,
// and the scrubbed center pixel must be clear background.

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include "SkinningPixelRig.h"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "Engine/Animation/AnimationKeyFrame.h"
#include "Engine/Animation/AnimationLocalTimeline.h"
#include "Engine/Animation/Skeleton.h"
#include "Engine/Animation/SkinnedMesh.h"
#include "Engine/Animation/SkinningComponent.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/IGraphicsFactory.h"
#include "Engine/Core/IRenderContext.h"
#include "Engine/Core/RHI/MeshRenderer.h"
#include "Engine/Core/RenderResources/Shader.h"
#include "Engine/Core/RHI/TextureGpuResource.h"
#include "Engine/Core/Renderer/Mesh.h"
#include "AssetImport/MaterialRuntimeBinding.h"
#include "Engine/Core/Renderer/PerspectiveCamera.h"
#include "Engine/OpenGL/OpenGLContext.h"
#include "Engine/OpenGL/OpenGLGraphicsFactory.h"

#include <gtest/gtest.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

namespace {

using Engine::GameObject;
using Engine::MeshComponent;
using Engine::MeshRenderer;
using Engine::PerspectiveCamera;

constexpr int kSize = 64;

TEST(SkinnedDrawPixelTest, ScrubbedPoseMovesRenderedPixels) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "SkinnedDrawPixel", nullptr, nullptr);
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

    // Rig: one root bone; timeline lifts it +2.5Y over 1s.
    auto skeleton = std::make_shared<Engine::Skeleton>();
    skeleton->AddRootBone("root", Engine::Mat4());
    auto timeline =
        std::make_shared<Engine::AnimationLocalTimeline>("lift");
    auto& track = timeline->AddFloatTrack("root.position");
    track.SetPropertyType(Engine::AnimationPropertyType::Vec3);
    track.AddKeyFrame(Engine::KeyFrameVec3{0.0f, Engine::Vec3(0, 0, 0)});
    track.AddKeyFrame(Engine::KeyFrameVec3{1.0f, Engine::Vec3(0, 2.5f, 0)});
    timeline->SetDuration(1.0f);
    timeline->Play();

    const std::array<Engine::Vec3, 3> positions = {
        Engine::Vec3(-1, -1, 0), Engine::Vec3(1, -1, 0),
        Engine::Vec3(0, 1, 0)};
    std::vector<Engine::SkinnedVertex> skinnedVertices;
    std::vector<Engine::Vertex3D> staticVertices;
    for (const auto& p : positions) {
        Engine::SkinnedVertex sv;
        sv.position = p;
        sv.normal = Engine::Vec3(0, 0, 1);
        sv.texCoord = Engine::Vec2(0, 0);
        sv.boneWeights[0] = 1.0f;
        skinnedVertices.push_back(sv);
        Engine::Vertex3D v;
        v.position = p;
        v.normal = Engine::Vec3(0, 0, 1);
        staticVertices.push_back(v);
    }
    auto skinnedMesh = std::make_shared<Engine::SkinnedMesh>(
        skinnedVertices, std::vector<uint32_t>{0, 1, 2});

    auto go = std::make_shared<GameObject>("Skinned");
    auto* mc = go->AddComponent<MeshComponent>();
    mc->SetMesh(std::make_shared<Engine::Mesh>(
        staticVertices, std::vector<uint32_t>{0, 1, 2}));
    auto* skin = go->AddComponent<Engine::SkinningComponent>();
    ASSERT_NE(skin, nullptr);
    skin->SetSkeleton(skeleton);
    skin->SetSkinnedMesh(skinnedMesh);
    skin->SetAnimation(timeline);
    std::vector<GameObject*> objects{go.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(shader);
    renderer.SetAmbientColor({1.0f, 1.0f, 1.0f});
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    auto drawCenter = [&]() {
        glfwMakeContextCurrent(window);
        gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl.Viewport(0, 0, kSize, kSize);
        gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        gl.ClearDepth(0.0); // reverse-Z camera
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

    skin->ScrubTo(0.0f);
    const auto bind = drawCenter();
    skin->ScrubTo(1.0f);
    const auto scrubbed = drawCenter();

    EXPECT_GT(static_cast<int>(bind[0]), 100)
        << "bind-pose center pixel must be lit, got " << (int)bind[0];
    EXPECT_LT(static_cast<int>(scrubbed[0]), 50)
        << "scrubbed center pixel must be cleared background, got "
        << (int)scrubbed[0];

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &fboColor);
    gl.DeleteRenderbuffers(1, &fboDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

// Skeletons past the old 64-bone shader budget (66 bones here, vertices
// weighted to bone 65) must still skin instead of falling back to the
// static bind-pose draw on the main pass.
TEST(SkinnedDrawPixelTest, Beyond64BonesStillSkins) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "SkinnedDrawPixel65", nullptr, nullptr);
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

    // 66-bone identity chain; vertices ride bone 65 only.
    auto skeleton = std::make_shared<Engine::Skeleton>();
    skeleton->AddRootBone("b0", Engine::Mat4());
    for (int i = 1; i < 66; ++i)
        skeleton->AddBone("b" + std::to_string(i),
                          "b" + std::to_string(i - 1), Engine::Mat4());
    auto timeline =
        std::make_shared<Engine::AnimationLocalTimeline>("lift65");
    auto& track = timeline->AddFloatTrack("b65.position");
    track.SetPropertyType(Engine::AnimationPropertyType::Vec3);
    track.AddKeyFrame(Engine::KeyFrameVec3{0.0f, Engine::Vec3(0, 0, 0)});
    track.AddKeyFrame(Engine::KeyFrameVec3{1.0f, Engine::Vec3(0, 2.5f, 0)});
    timeline->SetDuration(1.0f);
    timeline->Play();

    const std::array<Engine::Vec3, 3> positions = {
        Engine::Vec3(-1, -1, 0), Engine::Vec3(1, -1, 0),
        Engine::Vec3(0, 1, 0)};
    std::vector<Engine::SkinnedVertex> skinnedVertices;
    std::vector<Engine::Vertex3D> staticVertices;
    for (const auto& p : positions) {
        Engine::SkinnedVertex sv;
        sv.position = p;
        sv.normal = Engine::Vec3(0, 0, 1);
        sv.texCoord = Engine::Vec2(0, 0);
        sv.boneIndices[0] = 65;
        sv.boneWeights[0] = 1.0f;
        skinnedVertices.push_back(sv);
        Engine::Vertex3D v;
        v.position = p;
        v.normal = Engine::Vec3(0, 0, 1);
        staticVertices.push_back(v);
    }
    auto skinnedMesh = std::make_shared<Engine::SkinnedMesh>(
        skinnedVertices, std::vector<uint32_t>{0, 1, 2});

    auto go = std::make_shared<GameObject>("Skinned66");
    auto* mc = go->AddComponent<MeshComponent>();
    mc->SetMesh(std::make_shared<Engine::Mesh>(
        staticVertices, std::vector<uint32_t>{0, 1, 2}));
    auto* skin = go->AddComponent<Engine::SkinningComponent>();
    ASSERT_NE(skin, nullptr);
    skin->SetSkeleton(skeleton);
    skin->SetSkinnedMesh(skinnedMesh);
    skin->SetAnimation(timeline);
    std::vector<GameObject*> objects{go.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(shader);
    renderer.SetAmbientColor({1.0f, 1.0f, 1.0f});
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    auto drawCenter = [&]() {
        glfwMakeContextCurrent(window);
        gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl.Viewport(0, 0, kSize, kSize);
        gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        gl.ClearDepth(0.0); // reverse-Z camera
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

    skin->ScrubTo(0.0f);
    const auto bind = drawCenter();
    skin->ScrubTo(1.0f);
    ASSERT_EQ(skin->GetSkinningMatrices().size(), 66u)
        << "test must exercise the >64-bone path";
    const auto scrubbed = drawCenter();

    EXPECT_GT(static_cast<int>(bind[0]), 100)
        << "bind-pose center pixel must be lit, got " << (int)bind[0];
    EXPECT_LT(static_cast<int>(scrubbed[0]), 50)
        << "66-bone skeleton must skin (not static fallback), got "
        << (int)scrubbed[0];

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &fboColor);
    gl.DeleteRenderbuffers(1, &fboDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

// Depth-prepass two-pass consistency: pass 1 (depth) and pass 2 (color,
// GL_EQUAL) must deform identically. One-sided skinning would either
// punch a hole (depth moved, color culled by EQUAL) or leave the bind
// triangle lit after scrubbing — both assertions together catch either.
TEST(SkinnedDrawPixelTest, DepthPrePassDeformsBothPasses) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "SkinnedPrepass", nullptr, nullptr);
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
    auto depthShader = factory->CreateShader(
        Engine::Test::ResolveRepoAssetPath("assets/shaders/depth_only.vert"),
        Engine::Test::ResolveRepoAssetPath("assets/shaders/depth_only.frag"));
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

    auto skeleton = std::make_shared<Engine::Skeleton>();
    skeleton->AddRootBone("root", Engine::Mat4());
    auto timeline =
        std::make_shared<Engine::AnimationLocalTimeline>("lift");
    auto& track = timeline->AddFloatTrack("root.position");
    track.SetPropertyType(Engine::AnimationPropertyType::Vec3);
    track.AddKeyFrame(Engine::KeyFrameVec3{0.0f, Engine::Vec3(0, 0, 0)});
    track.AddKeyFrame(Engine::KeyFrameVec3{1.0f, Engine::Vec3(0, 2.5f, 0)});
    timeline->SetDuration(1.0f);
    timeline->Play();

    const std::array<Engine::Vec3, 3> positions = {
        Engine::Vec3(-1, -1, 0), Engine::Vec3(1, -1, 0),
        Engine::Vec3(0, 1, 0)};
    std::vector<Engine::SkinnedVertex> skinnedVertices;
    std::vector<Engine::Vertex3D> staticVertices;
    for (const auto& p : positions) {
        Engine::SkinnedVertex sv;
        sv.position = p;
        sv.normal = Engine::Vec3(0, 0, 1);
        sv.texCoord = Engine::Vec2(0, 0);
        sv.boneWeights[0] = 1.0f;
        skinnedVertices.push_back(sv);
        Engine::Vertex3D v;
        v.position = p;
        v.normal = Engine::Vec3(0, 0, 1);
        staticVertices.push_back(v);
    }
    auto skinnedMesh = std::make_shared<Engine::SkinnedMesh>(
        skinnedVertices, std::vector<uint32_t>{0, 1, 2});

    auto go = std::make_shared<GameObject>("SkinnedPrepass");
    auto* mc = go->AddComponent<MeshComponent>();
    mc->SetMesh(std::make_shared<Engine::Mesh>(
        staticVertices, std::vector<uint32_t>{0, 1, 2}));
    auto* skin = go->AddComponent<Engine::SkinningComponent>();
    ASSERT_NE(skin, nullptr);
    skin->SetSkeleton(skeleton);
    skin->SetSkinnedMesh(skinnedMesh);
    skin->SetAnimation(timeline);
    std::vector<GameObject*> objects{go.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(shader);
    renderer.SetDepthShader(depthShader);
    renderer.SetAmbientColor({1.0f, 1.0f, 1.0f});
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    auto drawCenter = [&]() {
        glfwMakeContextCurrent(window);
        gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl.Viewport(0, 0, kSize, kSize);
        gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        gl.ClearDepth(0.0); // reverse-Z camera
        gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        gl.Enable(GL_DEPTH_TEST);
        gl.DepthFunc(GL_GREATER);
        renderer.RenderWithDepthPrePass(objects);
        gl.Finish();
        std::array<uint8_t, 4> out{0, 0, 0, 0};
        gl.ReadPixels(kSize / 2, kSize / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE,
                      out.data());
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        return out;
    };

    skin->ScrubTo(0.0f);
    const auto bind = drawCenter();
    skin->ScrubTo(1.0f);
    const auto scrubbed = drawCenter();

    EXPECT_GT(static_cast<int>(bind[0]), 100)
        << "prepass bind-pose center pixel must be lit, got " << (int)bind[0];
    EXPECT_LT(static_cast<int>(scrubbed[0]), 50)
        << "prepass scrubbed center pixel must be cleared background, got "
        << (int)scrubbed[0];

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &fboColor);
    gl.DeleteRenderbuffers(1, &fboDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

// Object-ID pick pass must rasterize the scrubbed pose, not the bind
// pose: at bind the center pixel carries the entity id, after
// ScrubTo(1.0) the center has no hit (sentinel survives).
TEST(SkinnedDrawPixelTest, ObjectIdPassUsesScrubbedPose) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "SkinnedPick", nullptr, nullptr);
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

    auto pickShader = factory->CreateShader(
        Engine::Test::ResolveRepoAssetPath("assets/shaders/mesh_pick.vert"),
        Engine::Test::ResolveRepoAssetPath("assets/shaders/pick.frag"));
    ASSERT_TRUE(pickShader && pickShader->GetNativeHandle() != 0)
        << "mesh_pick program failed to compile/link";

    // FBO: attachment 0 unused RGBA8 (pick.frag writes location 1),
    // attachment 1 RGBA32I for the integer entity id.
    uint32_t fbo = 0, color0 = 0, ids = 0, depth = 0;
    gl.GenFramebuffers(1, &fbo);
    gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
    gl.GenTextures(1, &color0);
    gl.BindTexture(GL_TEXTURE_2D, color0);
    gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kSize, kSize, 0, GL_RGBA,
                  GL_UNSIGNED_BYTE, nullptr);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                            GL_TEXTURE_2D, color0, 0);
    gl.GenTextures(1, &ids);
    gl.BindTexture(GL_TEXTURE_2D, ids);
    gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32I, kSize, kSize, 0, GL_RGBA_INTEGER,
                  GL_INT, nullptr);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1,
                            GL_TEXTURE_2D, ids, 0);
    gl.GenRenderbuffers(1, &depth);
    gl.BindRenderbuffer(GL_RENDERBUFFER, depth);
    gl.RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, kSize,
                           kSize);
    gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                               GL_RENDERBUFFER, depth);
    ASSERT_EQ(gl.CheckFramebufferStatus(GL_FRAMEBUFFER),
              static_cast<uint32_t>(GL_FRAMEBUFFER_COMPLETE));
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);

    auto skeleton = std::make_shared<Engine::Skeleton>();
    skeleton->AddRootBone("root", Engine::Mat4());
    auto timeline =
        std::make_shared<Engine::AnimationLocalTimeline>("lift");
    auto& track = timeline->AddFloatTrack("root.position");
    track.SetPropertyType(Engine::AnimationPropertyType::Vec3);
    track.AddKeyFrame(Engine::KeyFrameVec3{0.0f, Engine::Vec3(0, 0, 0)});
    track.AddKeyFrame(Engine::KeyFrameVec3{1.0f, Engine::Vec3(0, 2.5f, 0)});
    timeline->SetDuration(1.0f);
    timeline->Play();

    const std::array<Engine::Vec3, 3> positions = {
        Engine::Vec3(-1, -1, 0), Engine::Vec3(1, -1, 0),
        Engine::Vec3(0, 1, 0)};
    std::vector<Engine::SkinnedVertex> skinnedVertices;
    std::vector<Engine::Vertex3D> staticVertices;
    for (const auto& p : positions) {
        Engine::SkinnedVertex sv;
        sv.position = p;
        sv.normal = Engine::Vec3(0, 0, 1);
        sv.texCoord = Engine::Vec2(0, 0);
        sv.boneWeights[0] = 1.0f;
        skinnedVertices.push_back(sv);
        Engine::Vertex3D v;
        v.position = p;
        v.normal = Engine::Vec3(0, 0, 1);
        staticVertices.push_back(v);
    }
    auto skinnedMesh = std::make_shared<Engine::SkinnedMesh>(
        skinnedVertices, std::vector<uint32_t>{0, 1, 2});

    auto go = std::make_shared<GameObject>("SkinnedPick");
    auto* mc = go->AddComponent<MeshComponent>();
    mc->SetMesh(std::make_shared<Engine::Mesh>(
        staticVertices, std::vector<uint32_t>{0, 1, 2}));
    auto* skin = go->AddComponent<Engine::SkinningComponent>();
    ASSERT_NE(skin, nullptr);
    skin->SetSkeleton(skeleton);
    skin->SetSkinnedMesh(skinnedMesh);
    skin->SetAnimation(timeline);
    std::vector<GameObject*> objects{go.get()};
    const int expectedId = static_cast<int>(go->GetID());
    ASSERT_GT(expectedId, 0);

    MeshRenderer renderer(*factory, *context);
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    auto drawCenterId = [&]() {
        glfwMakeContextCurrent(window);
        gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
        const GLenum buffers[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        gl.DrawBuffers(2, buffers);
        gl.Viewport(0, 0, kSize, kSize);
        const GLint sentinel[4] = {-7, -7, -7, -7};
        gl.ClearBufferiv(GL_COLOR, 1, sentinel);
        gl.ClearDepth(0.0); // reverse-Z camera
        gl.Clear(GL_DEPTH_BUFFER_BIT);
        gl.Enable(GL_DEPTH_TEST);
        gl.DepthFunc(GL_GREATER);
        const uint32_t draws = renderer.RenderObjectIds(objects, pickShader);
        EXPECT_EQ(draws, 1u);
        gl.Finish();
        gl.ReadBuffer(GL_COLOR_ATTACHMENT1);
        GLint out = 0;
        gl.ReadPixels(kSize / 2, kSize / 2, 1, 1, GL_RED_INTEGER, GL_INT,
                      &out);
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        return static_cast<int>(out);
    };

    skin->ScrubTo(0.0f);
    const int bindId = drawCenterId();
    skin->ScrubTo(1.0f);
    const int scrubbedId = drawCenterId();

    EXPECT_EQ(bindId, expectedId)
        << "bind-pose pick must hit the entity (pick shader constant?)";
    EXPECT_EQ(scrubbedId, -7)
        << "scrubbed pick center must miss (sentinel), got " << scrubbedId;

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &color0);
    gl.DeleteTextures(1, &ids);
    gl.DeleteRenderbuffers(1, &depth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

// Depth prepass frustum culling: the behind-camera cube must be
// skipped in BOTH passes (2 draws total for the visible cube), and
// the visible cube still shades lit through the EQUAL-depth path.
TEST(SkinnedDrawPixelTest, DepthPrePassCullsOutsideFrustum) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "PrepassCull", nullptr, nullptr);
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

    auto shader = factory->CreateShader(
        Engine::Test::ResolveRepoAssetPath("assets/shaders/3d_lit.vert"),
        Engine::Test::ResolveRepoAssetPath("assets/shaders/3d_lit.frag"));
    auto depthShader = factory->CreateShader(
        Engine::Test::ResolveRepoAssetPath("assets/shaders/depth_only.vert"),
        Engine::Test::ResolveRepoAssetPath("assets/shaders/depth_only.frag"));
    ASSERT_TRUE(shader && shader->GetNativeHandle() != 0)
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

    const auto makeCube = [](const char* name, const Engine::Vec3& pos) {
        auto go = std::make_shared<GameObject>(name);
        auto* mc = go->AddComponent<MeshComponent>();
        mc->SetMesh(std::make_shared<Engine::Mesh>(
            Engine::Mesh::CreateCube(2.0f)));
        go->GetTransform().SetPosition(pos);
        return go;
    };
    auto visible = makeCube("Visible", {0, 0, 0});
    auto behind = makeCube("Behind", {0, 0, 14});
    std::vector<GameObject*> objects{visible.get(), behind.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(shader);
    renderer.SetDepthShader(depthShader);
    renderer.SetAmbientColor({1.0f, 1.0f, 1.0f});
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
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
    renderer.RenderWithDepthPrePass(objects);
    gl.Finish();
    const uint32_t draws = rendererContext.GetAndResetDrawCallCount();
    EXPECT_EQ(draws, 2u)
        << "behind-camera cube must be culled in both passes, draws="
        << draws;

    std::array<uint8_t, 4> out{0, 0, 0, 0};
    gl.ReadPixels(kSize / 2, kSize / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE,
                  out.data());
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    EXPECT_GT(static_cast<int>(out[0]), 100)
        << "visible cube center must stay lit, got " << (int)out[0];

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &fboColor);
    gl.DeleteRenderbuffers(1, &fboDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

// Object-ID pass frustum culling: the behind-camera cube cannot be
// picked and must not draw; the visible cube still hits at center.
TEST(SkinnedDrawPixelTest, ObjectIdPassCullsOutsideFrustum) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "PickCull", nullptr, nullptr);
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

    auto pickShader = factory->CreateShader(
        Engine::Test::ResolveRepoAssetPath("assets/shaders/mesh_pick.vert"),
        Engine::Test::ResolveRepoAssetPath("assets/shaders/pick.frag"));
    ASSERT_TRUE(pickShader && pickShader->GetNativeHandle() != 0)
        << "mesh_pick program failed to compile/link";

    uint32_t fbo = 0, color0 = 0, ids = 0, depth = 0;
    gl.GenFramebuffers(1, &fbo);
    gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
    gl.GenTextures(1, &color0);
    gl.BindTexture(GL_TEXTURE_2D, color0);
    gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kSize, kSize, 0, GL_RGBA,
                  GL_UNSIGNED_BYTE, nullptr);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                            GL_TEXTURE_2D, color0, 0);
    gl.GenTextures(1, &ids);
    gl.BindTexture(GL_TEXTURE_2D, ids);
    gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32I, kSize, kSize, 0, GL_RGBA_INTEGER,
                  GL_INT, nullptr);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1,
                            GL_TEXTURE_2D, ids, 0);
    gl.GenRenderbuffers(1, &depth);
    gl.BindRenderbuffer(GL_RENDERBUFFER, depth);
    gl.RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, kSize,
                           kSize);
    gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                               GL_RENDERBUFFER, depth);
    ASSERT_EQ(gl.CheckFramebufferStatus(GL_FRAMEBUFFER),
              static_cast<uint32_t>(GL_FRAMEBUFFER_COMPLETE));
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);

    const auto makeCube = [](const char* name, const Engine::Vec3& pos) {
        auto go = std::make_shared<GameObject>(name);
        auto* mc = go->AddComponent<MeshComponent>();
        mc->SetMesh(std::make_shared<Engine::Mesh>(
            Engine::Mesh::CreateCube(2.0f)));
        go->GetTransform().SetPosition(pos);
        return go;
    };
    auto visible = makeCube("Visible", {0, 0, 0});
    auto behind = makeCube("Behind", {0, 0, 14});
    std::vector<GameObject*> objects{visible.get(), behind.get()};
    const int expectedId = static_cast<int>(visible->GetID());
    ASSERT_GT(expectedId, 0);

    MeshRenderer renderer(*factory, *context);
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    glfwMakeContextCurrent(window);
    gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
    const GLenum buffers[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    gl.DrawBuffers(2, buffers);
    gl.Viewport(0, 0, kSize, kSize);
    const GLint sentinel[4] = {-7, -7, -7, -7};
    gl.ClearBufferiv(GL_COLOR, 1, sentinel);
    gl.ClearDepth(0.0);
    gl.Clear(GL_DEPTH_BUFFER_BIT);
    gl.Enable(GL_DEPTH_TEST);
    gl.DepthFunc(GL_GREATER);
    const uint32_t draws = renderer.RenderObjectIds(objects, pickShader);
    EXPECT_EQ(draws, 1u)
        << "behind-camera cube must be culled from the pick pass, draws="
        << draws;
    gl.Finish();
    gl.ReadBuffer(GL_COLOR_ATTACHMENT1);
    GLint out = 0;
    gl.ReadPixels(kSize / 2, kSize / 2, 1, 1, GL_RED_INTEGER, GL_INT, &out);
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    EXPECT_EQ(static_cast<int>(out), expectedId)
        << "visible cube center must still pick its entity id, got " << out;

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &color0);
    gl.DeleteTextures(1, &ids);
    gl.DeleteRenderbuffers(1, &depth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

// ExtractScene -> ExecuteRenderPackets must deform from the extraction
// snapshot: bind center lit (with a skinning snapshot attached),
// scrubbed center cleared.
TEST(SkinnedDrawPixelTest, ExtractSceneUsesScrubbedPose) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "SkinnedExtract", nullptr, nullptr);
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

    auto skeleton = std::make_shared<Engine::Skeleton>();
    skeleton->AddRootBone("root", Engine::Mat4());
    auto timeline =
        std::make_shared<Engine::AnimationLocalTimeline>("lift");
    auto& track = timeline->AddFloatTrack("root.position");
    track.SetPropertyType(Engine::AnimationPropertyType::Vec3);
    track.AddKeyFrame(Engine::KeyFrameVec3{0.0f, Engine::Vec3(0, 0, 0)});
    track.AddKeyFrame(Engine::KeyFrameVec3{1.0f, Engine::Vec3(0, 2.5f, 0)});
    timeline->SetDuration(1.0f);
    timeline->Play();

    const std::array<Engine::Vec3, 3> positions = {
        Engine::Vec3(-1, -1, 0), Engine::Vec3(1, -1, 0),
        Engine::Vec3(0, 1, 0)};
    std::vector<Engine::SkinnedVertex> skinnedVertices;
    std::vector<Engine::Vertex3D> staticVertices;
    for (const auto& p : positions) {
        Engine::SkinnedVertex sv;
        sv.position = p;
        sv.normal = Engine::Vec3(0, 0, 1);
        sv.texCoord = Engine::Vec2(0, 0);
        sv.boneWeights[0] = 1.0f;
        skinnedVertices.push_back(sv);
        Engine::Vertex3D v;
        v.position = p;
        v.normal = Engine::Vec3(0, 0, 1);
        staticVertices.push_back(v);
    }
    auto skinnedMesh = std::make_shared<Engine::SkinnedMesh>(
        skinnedVertices, std::vector<uint32_t>{0, 1, 2});

    auto go = std::make_shared<GameObject>("SkinnedExtract");
    auto* mc = go->AddComponent<MeshComponent>();
    mc->SetMesh(std::make_shared<Engine::Mesh>(
        staticVertices, std::vector<uint32_t>{0, 1, 2}));
    auto* skin = go->AddComponent<Engine::SkinningComponent>();
    ASSERT_NE(skin, nullptr);
    skin->SetSkeleton(skeleton);
    skin->SetSkinnedMesh(skinnedMesh);
    skin->SetAnimation(timeline);
    std::vector<GameObject*> objects{go.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(shader);
    renderer.SetAmbientColor({1.0f, 1.0f, 1.0f});
    Engine::RHI::MeshSlotMap slots(64);
    renderer.SetMeshSlotMap(&slots);
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    auto drawCenter = [&]() {
        glfwMakeContextCurrent(window);
        Engine::RHI::SceneExtraction extraction;
        renderer.ExtractScene(objects, extraction);
        EXPECT_EQ(extraction.packets.size(), 1u);
        EXPECT_EQ(extraction.skinning.size(), 1u);
        if (!extraction.packets.empty())
            EXPECT_EQ(extraction.packets[0].skinningIndex, 0);
        gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl.Viewport(0, 0, kSize, kSize);
        gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        gl.ClearDepth(0.0); // reverse-Z camera
        gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        gl.Enable(GL_DEPTH_TEST);
        gl.DepthFunc(GL_GREATER);
        renderer.ExecuteRenderPackets(extraction);
        gl.Finish();
        std::array<uint8_t, 4> out{0, 0, 0, 0};
        gl.ReadPixels(kSize / 2, kSize / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE,
                      out.data());
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        return out;
    };

    skin->ScrubTo(0.0f);
    const auto bind = drawCenter();
    skin->ScrubTo(1.0f);
    const auto scrubbed = drawCenter();

    EXPECT_GT(static_cast<int>(bind[0]), 100)
        << "extract bind-pose center pixel must be lit, got " << (int)bind[0];
    EXPECT_LT(static_cast<int>(scrubbed[0]), 50)
        << "extract scrubbed center pixel must be cleared background, got "
        << (int)scrubbed[0];

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &fboColor);
    gl.DeleteRenderbuffers(1, &fboDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

// Dynamic morph: a "$morph0" track sweeps weight 0->1; every vertex
// delta is +2.5Y so the triangle leaves the center pixel at t=1.
// Snapshot-path frustum culling: a static packet behind the camera
// must not draw through ExecuteRenderPackets; the visible cube draws
// exactly once and stays lit.
TEST(SkinnedDrawPixelTest, SnapshotPacketsCullOutsideFrustum) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "SnapshotCull", nullptr, nullptr);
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

    const auto makeCube = [](const char* name, const Engine::Vec3& pos) {
        auto go = std::make_shared<GameObject>(name);
        auto* mc = go->AddComponent<MeshComponent>();
        mc->SetMesh(std::make_shared<Engine::Mesh>(
            Engine::Mesh::CreateCube(2.0f)));
        go->GetTransform().SetPosition(pos);
        return go;
    };
    auto visible = makeCube("Visible", {0, 0, 0});
    // Behind the camera at z=6 (camera looks down -Z toward origin).
    auto behind = makeCube("Behind", {0, 0, 14});
    std::vector<GameObject*> objects{visible.get(), behind.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(shader);
    renderer.SetAmbientColor({1.0f, 1.0f, 1.0f});
    Engine::RHI::MeshSlotMap slots(64);
    renderer.SetMeshSlotMap(&slots);
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    Engine::RHI::SceneExtraction extraction;
    renderer.ExtractScene(objects, extraction);
    ASSERT_EQ(extraction.packets.size(), 2u);

    glfwMakeContextCurrent(window);
    gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
    gl.Viewport(0, 0, kSize, kSize);
    gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    gl.ClearDepth(0.0);
    gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    gl.Enable(GL_DEPTH_TEST);
    gl.DepthFunc(GL_GREATER);
    rendererContext.GetAndResetDrawCallCount();
    renderer.ExecuteRenderPackets(extraction);
    gl.Finish();
    const uint32_t draws = rendererContext.GetAndResetDrawCallCount();
    EXPECT_EQ(draws, 1u)
        << "behind-camera static packet must be culled, draws=" << draws;

    std::array<uint8_t, 4> out{0, 0, 0, 0};
    gl.ReadPixels(kSize / 2, kSize / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE,
                  out.data());
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    EXPECT_GT(static_cast<int>(out[0]), 100)
        << "visible cube center must stay lit, got " << (int)out[0];

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &fboColor);
    gl.DeleteRenderbuffers(1, &fboDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

TEST(SkinnedDrawPixelTest, MorphWeightMovesRenderedPixels) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "SkinnedMorph", nullptr, nullptr);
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

    auto skeleton = std::make_shared<Engine::Skeleton>();
    skeleton->AddRootBone("root", Engine::Mat4());
    auto timeline =
        std::make_shared<Engine::AnimationLocalTimeline>("morph");
    auto& mtrack = timeline->AddFloatTrack("$morph0");
    mtrack.AddKeyFrame(Engine::KeyFrameFloat{0.0f, 0.0f});
    mtrack.AddKeyFrame(Engine::KeyFrameFloat{1.0f, 1.0f});
    timeline->SetDuration(1.0f);
    timeline->Play();

    const std::array<Engine::Vec3, 3> positions = {
        Engine::Vec3(-1, -1, 0), Engine::Vec3(1, -1, 0),
        Engine::Vec3(0, 1, 0)};
    std::vector<Engine::SkinnedVertex> skinnedVertices;
    std::vector<Engine::Vertex3D> staticVertices;
    for (const auto& p : positions) {
        Engine::SkinnedVertex sv;
        sv.position = p;
        sv.normal = Engine::Vec3(0, 0, 1);
        sv.texCoord = Engine::Vec2(0, 0);
        sv.boneWeights[0] = 1.0f;
        skinnedVertices.push_back(sv);
        Engine::Vertex3D v;
        v.position = p;
        v.normal = Engine::Vec3(0, 0, 1);
        staticVertices.push_back(v);
    }
    auto skinnedMesh = std::make_shared<Engine::SkinnedMesh>(
        skinnedVertices, std::vector<uint32_t>{0, 1, 2});

    auto morphs = std::make_shared<Engine::MorphSet>();
    morphs->targetCount = 1;
    morphs->vertexCount = 3;
    morphs->deltas = {Engine::Vec3(0, 2.5f, 0), Engine::Vec3(0, 2.5f, 0),
                      Engine::Vec3(0, 2.5f, 0)};
    ASSERT_TRUE(morphs->IsValid());

    auto go = std::make_shared<GameObject>("Morph");
    auto* mc = go->AddComponent<MeshComponent>();
    mc->SetMesh(std::make_shared<Engine::Mesh>(
        staticVertices, std::vector<uint32_t>{0, 1, 2}));
    auto* skin = go->AddComponent<Engine::SkinningComponent>();
    ASSERT_NE(skin, nullptr);
    skin->SetSkeleton(skeleton);
    skin->SetSkinnedMesh(skinnedMesh);
    skin->SetAnimation(timeline);
    skin->SetMorphSet(morphs);
    std::vector<GameObject*> objects{go.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(shader);
    renderer.SetAmbientColor({1.0f, 1.0f, 1.0f});
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    auto drawCenter = [&]() {
        glfwMakeContextCurrent(window);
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
        gl.ReadPixels(kSize / 2, kSize / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE,
                      out.data());
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        return out;
    };

    skin->ScrubTo(0.0f);
    EXPECT_FLOAT_EQ(skin->GetMorphWeights()[0], 0.0f);
    const auto bind = drawCenter();
    skin->ScrubTo(1.0f);
    EXPECT_FLOAT_EQ(skin->GetMorphWeights()[0], 1.0f);
    const auto morphed = drawCenter();

    EXPECT_GT(static_cast<int>(bind[0]), 100)
        << "weight-0 center pixel must be lit, got " << (int)bind[0];
    EXPECT_LT(static_cast<int>(morphed[0]), 50)
        << "weight-1 center pixel must be cleared background, got "
        << (int)morphed[0];

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &fboColor);
    gl.DeleteRenderbuffers(1, &fboDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

// Unskinned dynamic morph: static triangle + morph-only component
// (no skeleton). Weight 0->1 moves the triangle off center.
// Tangent morph: base tangent (1,0,0) + delta (-1,1,0) at weight 1
// rotates the tangent to (0,1,0). The 1x1 normal map encodes the
// tangent-space +Y direction, so the world normal follows the
// bitangent: +Y (lit) at weight 0, -X (unlit) at weight 1. Clearing
// the tangent deltas restores the lit pixel (control).
TEST(SkinnedDrawPixelTest, MorphTangentDeltaRotatesNormalMappedPixels) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "MorphTangent", nullptr, nullptr);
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

    // 1x1 normal map, tangent-space (0,1,0) -> RGBA (128,255,128,255).
    static const uint8_t kNormalPng[] = {
        137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82,
        0, 0, 0, 1, 0, 0, 0, 1, 8, 6, 0, 0, 0, 31, 21, 196, 137,
        0, 0, 0, 13, 73, 68, 65, 84, 120, 156, 99, 104, 248, 223, 240,
        31, 0, 7, 1, 2, 255, 39, 31, 202, 23, 0, 0, 0, 0, 73, 69, 78,
        68, 174, 66, 96, 130};
    const std::string normalPath =
        (std::filesystem::temp_directory_path() /
         "morph_tangent_normal.png")
            .string();
    {
        std::ofstream out(normalPath, std::ios::binary);
        out.write(reinterpret_cast<const char*>(kNormalPng),
                  sizeof(kNormalPng));
    }
    Engine::TextureGpuCache textureCache;
    Engine::TextureGpuResourceKey texKey;
    texKey.identity = Engine::TextureGpuCache::HashBytes(
        normalPath.data(), normalPath.size());
    texKey.contentDigest = Engine::TextureGpuCache::HashBytes(
        kNormalPng, sizeof(kNormalPng));
    texKey.uploadSemantics = 2; // data/linear, like the normal slots
    const auto normalTex =
        textureCache.Acquire(texKey, normalPath, 1, 1, false, *factory);
    ASSERT_NE(normalTex, nullptr) << "normal texture acquire failed";
    ASSERT_TRUE(normalTex->IsValid());

    auto skeleton = std::make_shared<Engine::Skeleton>();
    skeleton->AddRootBone("root", Engine::Mat4());
    auto timeline =
        std::make_shared<Engine::AnimationLocalTimeline>("morph");
    auto& mtrack = timeline->AddFloatTrack("$morph0");
    mtrack.AddKeyFrame(Engine::KeyFrameFloat{0.0f, 0.0f});
    mtrack.AddKeyFrame(Engine::KeyFrameFloat{1.0f, 1.0f});
    timeline->SetDuration(1.0f);
    // Deliberately not Play(): ScrubTo seeks deterministically.

    const std::array<Engine::Vec3, 3> positions = {
        Engine::Vec3(-1, -1, 0), Engine::Vec3(1, -1, 0),
        Engine::Vec3(0, 1, 0)};
    std::vector<Engine::SkinnedVertex> skinnedVertices;
    std::vector<Engine::Vertex3D> staticVertices;
    for (const auto& p : positions) {
        Engine::SkinnedVertex sv;
        sv.position = p;
        sv.normal = Engine::Vec3(0, 0, 1);
        sv.texCoord = Engine::Vec2(0, 0);
        sv.tangent = Engine::Vec4(1, 0, 0, 1);
        sv.boneWeights[0] = 1.0f;
        skinnedVertices.push_back(sv);
        Engine::Vertex3D v;
        v.position = p;
        v.normal = Engine::Vec3(0, 0, 1);
        v.tangent = Engine::Vec4(1, 0, 0, 1);
        staticVertices.push_back(v);
    }
    auto skinnedMesh = std::make_shared<Engine::SkinnedMesh>(
        skinnedVertices, std::vector<uint32_t>{0, 1, 2});

    auto morphs = std::make_shared<Engine::MorphSet>();
    morphs->targetCount = 1;
    morphs->vertexCount = 3;
    morphs->deltas = {Engine::Vec3(0, 0, 0), Engine::Vec3(0, 0, 0),
                      Engine::Vec3(0, 0, 0)};
    morphs->tangentDeltas = {Engine::Vec3(-1, 1, 0), Engine::Vec3(-1, 1, 0),
                             Engine::Vec3(-1, 1, 0)};
    ASSERT_TRUE(morphs->IsValid());

    auto go = std::make_shared<GameObject>("MorphTangent");
    auto* mc = go->AddComponent<MeshComponent>();
    mc->m_Color = {1.0f, 1.0f, 1.0f, 1.0f};
    mc->SetMesh(std::make_shared<Engine::Mesh>(
        staticVertices, std::vector<uint32_t>{0, 1, 2}));
    auto* skin = go->AddComponent<Engine::SkinningComponent>();
    ASSERT_NE(skin, nullptr);
    skin->SetSkeleton(skeleton);
    skin->SetSkinnedMesh(skinnedMesh);
    skin->SetAnimation(timeline);
    skin->SetMorphSet(morphs);
    std::vector<GameObject*> objects{go.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(shader);
    renderer.SetAmbientColor({0.1f, 0.1f, 0.1f});
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);
    {
        MeshRenderer::Light light;
        light.intensity = 6.0f;
        renderer.AddLight(light);
    }

    auto drawCenter = [&]() {
        glfwMakeContextCurrent(window);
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
        gl.ReadPixels(kSize / 2, kSize / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE,
                      out.data());
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        return out;
    };

    // Bind the normal map through the material-binding channel.
    {
        Engine::AssetImport::MeshMaterialBinding binding;
        binding.firstMaterialAvailable = true;
        binding.slotCount = 1;
        Engine::AssetImport::MaterialBindingEntry entry;
        entry.available = true;
        entry.material.normal.present = true;
        entry.material.baseColorFactor[0] = 1.0f;
        entry.material.baseColorFactor[1] = 1.0f;
        entry.material.baseColorFactor[2] = 1.0f;
        entry.material.baseColorFactor[3] = 1.0f;
        entry.material.roughnessFactor = 1.0f;
        entry.material.metallicFactor = 0.0f;
        entry.normal.present = true;
        entry.normal.resolved = true;
        entry.normal.gpu = normalTex;
        binding.slots.push_back(entry);
        Engine::MeshGpuSpan span;
        span.firstIndex = 0;
        span.indexCount = 3;
        span.materialIndex = 0xFFFFFFFFu;
        const std::vector<uint8_t> flags(3, 0x07);
        Engine::MeshGpuResourceKey key;
        key.identity = mc->GetAssetIdentity();
        key.payloadDigest = Engine::MeshGpuCache::ComputePayloadDigest(
            staticVertices, std::vector<uint32_t>{0, 1, 2}, {span}, flags);
        renderer.SetMeshMaterialBinding(
            key,
            std::make_shared<const Engine::AssetImport::MeshMaterialBinding>(
                binding));
    }

    skin->ScrubTo(0.0f);
    const auto bind = drawCenter();
    skin->ScrubTo(1.0f);
    const auto morphed = drawCenter();

    // Control: clearing tangent deltas restores the lit pixel.
    morphs->tangentDeltas.clear();
    skin->ScrubTo(1.0f);
    const auto control = drawCenter();
    // Relative assertions (robust to the fixed light rig): the
    // tangent-morphed frame must differ strongly from both the
    // weight-0 frame and the cleared-deltas control at the same
    // weight, while bind and control (same effective tangent) agree.
    const int bindR = static_cast<int>(bind[0]);
    const int morphedR = static_cast<int>(morphed[0]);
    const int controlR = static_cast<int>(control[0]);
    EXPECT_GT(std::abs(bindR - morphedR), 40)
        << "tangent morph must change shading: bind=" << bindR
        << " morphed=" << morphedR << " control=" << controlR;
    EXPECT_GT(std::abs(controlR - morphedR), 40)
        << "clearing tangent deltas must restore base shading";
    EXPECT_NEAR(bindR, controlR, 15)
        << "weight-0 and cleared-deltas frames share the base tangent";

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &fboColor);
    gl.DeleteRenderbuffers(1, &fboDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

// Tangent handedness (9.166): the same 1x1 normal map encodes the
// tangent-space +Y direction. With tangent w=+1 the bitangent is
// cross(N,T)=+Y and the lit normal faces the overhead light; with
// w=-1 the bitangent flips to -Y and the center goes dark. Two
// static triangles side by side prove both signs in one draw.
TEST(SkinnedDrawPixelTest, TangentHandednessFlipsNormalMappedPixels) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "TangentHandedness", nullptr, nullptr);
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

    // 1x1 normal map, tangent-space (0,1,0) -> RGBA (128,255,128,255).
    static const uint8_t kNormalPng[] = {
        137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82,
        0, 0, 0, 1, 0, 0, 0, 1, 8, 6, 0, 0, 0, 31, 21, 196, 137,
        0, 0, 0, 13, 73, 68, 65, 84, 120, 156, 99, 104, 248, 223, 240,
        31, 0, 7, 1, 2, 255, 39, 31, 202, 23, 0, 0, 0, 0, 73, 69, 78,
        68, 174, 66, 96, 130};
    const std::string normalPath =
        (std::filesystem::temp_directory_path() /
         "tangent_handedness_normal.png")
            .string();
    {
        std::ofstream out(normalPath, std::ios::binary);
        out.write(reinterpret_cast<const char*>(kNormalPng),
                  sizeof(kNormalPng));
    }
    Engine::TextureGpuCache textureCache;
    Engine::TextureGpuResourceKey texKey;
    texKey.identity = Engine::TextureGpuCache::HashBytes(
        normalPath.data(), normalPath.size());
    texKey.contentDigest = Engine::TextureGpuCache::HashBytes(
        kNormalPng, sizeof(kNormalPng));
    texKey.uploadSemantics = 2;
    const auto normalTex =
        textureCache.Acquire(texKey, normalPath, 1, 1, false, *factory);
    ASSERT_NE(normalTex, nullptr) << "normal texture acquire failed";
    ASSERT_TRUE(normalTex->IsValid());

    const auto makeTriangle = [](float cx, float handedness) {
        std::vector<Engine::Vertex3D> verts;
        const Engine::Vec3 pts[3] = {Engine::Vec3(cx - 0.8f, -0.8f, 0),
                                     Engine::Vec3(cx + 0.8f, -0.8f, 0),
                                     Engine::Vec3(cx, 0.8f, 0)};
        for (const auto& p : pts) {
            Engine::Vertex3D v;
            v.position = p;
            v.normal = Engine::Vec3(0, 0, 1);
            v.tangent = Engine::Vec4(1, 0, 0, handedness);
            verts.push_back(v);
        }
        return verts;
    };
    const auto plusVerts = makeTriangle(-1.5f, 1.0f);
    const auto minusVerts = makeTriangle(1.5f, -1.0f);

    const auto makeObject = [](const char* name,
                               const std::vector<Engine::Vertex3D>& verts) {
        auto go = std::make_shared<GameObject>(name);
        auto* mc = go->AddComponent<MeshComponent>();
        mc->m_Color = {1.0f, 1.0f, 1.0f, 1.0f};
        mc->SetMesh(std::make_shared<Engine::Mesh>(
            verts, std::vector<uint32_t>{0, 1, 2}));
        return go;
    };
    auto plusObj = makeObject("HandedPlus", plusVerts);
    auto minusObj = makeObject("HandedMinus", minusVerts);
    std::vector<GameObject*> objects{plusObj.get(), minusObj.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(shader);
    renderer.SetAmbientColor({0.1f, 0.1f, 0.1f});
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);
    {
        MeshRenderer::Light light;
        light.intensity = 6.0f;
        renderer.AddLight(light);
    }

    {
        Engine::AssetImport::MeshMaterialBinding binding;
        binding.firstMaterialAvailable = true;
        binding.slotCount = 1;
        Engine::AssetImport::MaterialBindingEntry entry;
        entry.available = true;
        entry.material.normal.present = true;
        entry.material.baseColorFactor[0] = 1.0f;
        entry.material.baseColorFactor[1] = 1.0f;
        entry.material.baseColorFactor[2] = 1.0f;
        entry.material.baseColorFactor[3] = 1.0f;
        entry.material.roughnessFactor = 1.0f;
        entry.material.metallicFactor = 0.0f;
        entry.normal.present = true;
        entry.normal.resolved = true;
        entry.normal.gpu = normalTex;
        binding.slots.push_back(entry);
        const auto sharedBinding =
            std::make_shared<const Engine::AssetImport::MeshMaterialBinding>(
                binding);
        Engine::MeshGpuSpan span;
        span.firstIndex = 0;
        span.indexCount = 3;
        span.materialIndex = 0xFFFFFFFFu;
        const std::vector<uint8_t> flags(3, 0x07);
        for (const auto& [obj, verts] :
             {std::pair<const std::shared_ptr<GameObject>&,
                        const std::vector<Engine::Vertex3D>&>(plusObj,
                                                              plusVerts),
              std::pair<const std::shared_ptr<GameObject>&,
                        const std::vector<Engine::Vertex3D>&>(minusObj,
                                                              minusVerts)}) {
            auto* mc = obj->GetComponent<MeshComponent>();
            Engine::MeshGpuResourceKey key;
            key.identity = mc->GetAssetIdentity();
            key.payloadDigest = Engine::MeshGpuCache::ComputePayloadDigest(
                verts, std::vector<uint32_t>{0, 1, 2}, {span}, flags);
            renderer.SetMeshMaterialBinding(key, sharedBinding);
        }
    }

    const auto project = [&](const Engine::Vec3& world) {
        const glm::mat4 view = glm::make_mat4(camera.GetViewMatrix().Data());
        const glm::mat4 proj =
            glm::make_mat4(camera.GetProjectionMatrix().Data());
        const glm::vec4 clip =
            proj * view * glm::vec4(world.x, world.y, world.z, 1.0f);
        const glm::vec3 ndc = glm::vec3(clip) / clip.w;
        return std::pair<int, int>{
            static_cast<int>((ndc.x * 0.5f + 0.5f) * (kSize - 1)),
            static_cast<int>((ndc.y * 0.5f + 0.5f) * (kSize - 1))};
    };
    const auto [plusPx, plusPy] = project({-1.5f, 0.0f, 0.0f});
    const auto [minusPx, minusPy] = project({1.5f, 0.0f, 0.0f});

    glfwMakeContextCurrent(window);
    gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
    gl.Viewport(0, 0, kSize, kSize);
    gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    gl.ClearDepth(0.0);
    gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    gl.Enable(GL_DEPTH_TEST);
    gl.DepthFunc(GL_GREATER);
    renderer.Render(objects);
    gl.Finish();
    const auto readAt = [&](int px, int py) {
        std::array<uint8_t, 4> out{0, 0, 0, 0};
        gl.ReadPixels(px, py, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
        return out;
    };
    const auto plusPix = readAt(plusPx, plusPy);
    const auto minusPix = readAt(minusPx, minusPy);
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);

    const int plusR = static_cast<int>(plusPix[0]);
    const int minusR = static_cast<int>(minusPix[0]);
    EXPECT_GT(plusR, 50)
        << "w=+1 center must be lit (normal follows +Y bitangent), got "
        << plusR;
    EXPECT_GT(plusR - minusR, 40)
        << "w=-1 must go dark (bitangent flipped): plus=" << plusR
        << " minus=" << minusR;

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &fboColor);
    gl.DeleteRenderbuffers(1, &fboDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

TEST(SkinnedDrawPixelTest, StaticMorphMovesRenderedPixels) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "StaticMorph", nullptr, nullptr);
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

    auto timeline =
        std::make_shared<Engine::AnimationLocalTimeline>("morph");
    auto& mtrack = timeline->AddFloatTrack("$morph0");
    mtrack.AddKeyFrame(Engine::KeyFrameFloat{0.0f, 0.0f});
    mtrack.AddKeyFrame(Engine::KeyFrameFloat{1.0f, 1.0f});
    timeline->SetDuration(1.0f);
    timeline->Play();

    std::vector<Engine::Vertex3D> staticVertices;
    for (const auto& p : {Engine::Vec3(-1, -1, 0), Engine::Vec3(1, -1, 0),
                          Engine::Vec3(0, 1, 0)}) {
        Engine::Vertex3D v;
        v.position = p;
        v.normal = Engine::Vec3(0, 0, 1);
        staticVertices.push_back(v);
    }
    auto morphs = std::make_shared<Engine::MorphSet>();
    morphs->targetCount = 1;
    morphs->vertexCount = 3;
    morphs->deltas = {Engine::Vec3(0, 2.5f, 0), Engine::Vec3(0, 2.5f, 0),
                      Engine::Vec3(0, 2.5f, 0)};
    ASSERT_TRUE(morphs->IsValid());

    auto go = std::make_shared<GameObject>("StaticMorph");
    auto* mc = go->AddComponent<MeshComponent>();
    mc->SetMesh(std::make_shared<Engine::Mesh>(
        staticVertices, std::vector<uint32_t>{0, 1, 2}));
    auto* skin = go->AddComponent<Engine::SkinningComponent>();
    ASSERT_NE(skin, nullptr);
    skin->SetAnimation(timeline);
    skin->SetMorphSet(morphs);
    std::vector<GameObject*> objects{go.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(shader);
    renderer.SetAmbientColor({1.0f, 1.0f, 1.0f});
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    auto drawCenter = [&]() {
        glfwMakeContextCurrent(window);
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
        gl.ReadPixels(kSize / 2, kSize / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE,
                      out.data());
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        return out;
    };

    skin->ScrubTo(0.0f);
    const auto bind = drawCenter();
    skin->ScrubTo(1.0f);
    const auto morphed = drawCenter();

    EXPECT_GT(static_cast<int>(bind[0]), 100)
        << "static morph weight-0 center must be lit, got " << (int)bind[0];
    EXPECT_LT(static_cast<int>(morphed[0]), 50)
        << "static morph weight-1 center must be background, got "
        << (int)morphed[0];

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &fboColor);
    gl.DeleteRenderbuffers(1, &fboDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

// Vertex colors: RGB corners interpolate to a mid-grey center (not
// white), proving loc14 feeds the fragment base color.
TEST(SkinnedDrawPixelTest, VertexColorsTintCenterPixel) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "VertexColor", nullptr, nullptr);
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

    std::vector<Engine::Vertex3D> verts;
    const Engine::Vec3 positions[3] = {Engine::Vec3(-1, -1, 0),
                                       Engine::Vec3(1, -1, 0),
                                       Engine::Vec3(0, 1, 0)};
    const Engine::Vec4 colors[3] = {Engine::Vec4(1, 0, 0, 1),
                                    Engine::Vec4(0, 1, 0, 1),
                                    Engine::Vec4(0, 0, 1, 1)};
    for (int i = 0; i < 3; ++i) {
        Engine::Vertex3D v;
        v.position = positions[i];
        v.normal = Engine::Vec3(0, 0, 1);
        v.color = colors[i];
        verts.push_back(v);
    }
    auto go = std::make_shared<GameObject>("Colored");
    auto* mc = go->AddComponent<MeshComponent>();
    mc->SetMesh(std::make_shared<Engine::Mesh>(
        verts, std::vector<uint32_t>{0, 1, 2}));
    std::vector<GameObject*> objects{go.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(shader);
    renderer.SetAmbientColor({1.0f, 1.0f, 1.0f});
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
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
    renderer.Render(objects);
    gl.Finish();
    std::array<uint8_t, 4> center{0, 0, 0, 0};
    gl.ReadPixels(kSize / 2, kSize / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE,
                  center.data());
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);

    const int r = center[0], g = center[1], b = center[2];
    EXPECT_GT(std::min({r, g, b}), 30)
        << "center must be lit, got " << r << "," << g << "," << b;
    EXPECT_LT(std::max({r, g, b}), 190)
        << "RGB interpolation must dim the center below white, got " << r
        << "," << g << "," << b;
    EXPECT_LE(std::abs(r - g), 25) << "channels must roughly agree at center";

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &fboColor);
    gl.DeleteRenderbuffers(1, &fboDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

} // namespace

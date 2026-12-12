// Skinned shadow-caster verification: RenderShadowPass must write the
// CURRENT pose into the shadow map. A cube fully weighted to a root bone
// casts on the receiver at bind pose; after ScrubTo(1.0) moves the bone
// +3X the same receiver pixel must brighten back to (near) unshadowed.

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include "SkinningPixelRig.h"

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

Engine::SkinnedVertex MakeSkinned(const Engine::Vertex3D& v) {
    Engine::SkinnedVertex out;
    out.position = v.position;
    out.normal = v.normal;
    out.texCoord = Engine::Vec2(0, 0);
    out.boneWeights[0] = 1.0f;
    return out;
}

TEST(SkinnedShadowPixelTest, ScrubbedCasterMovesShadow) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "SkinnedShadow", nullptr, nullptr);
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
    ASSERT_TRUE(litShader && litShader->GetNativeHandle() != 0);
    ASSERT_TRUE(depthShader && depthShader->GetNativeHandle() != 0);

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

    // Receiver slab (static) + caster cube (skinned, root bone only).
    auto ground = std::make_shared<GameObject>("Ground");
    {
        auto* mc = ground->AddComponent<MeshComponent>();
        mc->SetMesh(std::make_shared<Engine::Mesh>(Engine::Mesh::CreateCube(1.0f)));
        ground->GetTransform().SetPosition({0, -0.1f, 0});
        ground->GetTransform().SetScale({24.0f, 0.2f, 24.0f});
    }
    auto cube = Engine::Mesh::CreateCube(1.0f);
    std::vector<Engine::SkinnedVertex> casterVertices;
    casterVertices.reserve(cube.GetVertices().size());
    for (const auto& v : cube.GetVertices())
        casterVertices.push_back(MakeSkinned(v));
    auto casterMesh = std::make_shared<Engine::SkinnedMesh>(
        std::move(casterVertices), cube.GetIndices());

    auto skeleton = std::make_shared<Engine::Skeleton>();
    skeleton->AddRootBone("root", Engine::Mat4());
    auto timeline =
        std::make_shared<Engine::AnimationLocalTimeline>("shift");
    auto& track = timeline->AddFloatTrack("root.position");
    track.SetPropertyType(Engine::AnimationPropertyType::Vec3);
    track.AddKeyFrame(Engine::KeyFrameVec3{0.0f, Engine::Vec3(0, 0, 0)});
    track.AddKeyFrame(Engine::KeyFrameVec3{1.0f, Engine::Vec3(3, 0, 0)});
    timeline->SetDuration(1.0f);
    timeline->Play();

    auto caster = std::make_shared<GameObject>("Caster");
    {
        auto* mc = caster->AddComponent<MeshComponent>();
        mc->SetMesh(std::make_shared<Engine::Mesh>(cube));
    }
    caster->GetTransform().SetPosition({0.6f, 1.2f, 0.6f});
    caster->GetTransform().SetScale({1.2f, 1.2f, 1.2f});
    auto* skin = caster->AddComponent<Engine::SkinningComponent>();
    ASSERT_NE(skin, nullptr);
    skin->SetSkeleton(skeleton);
    skin->SetSkinnedMesh(casterMesh);
    skin->SetAnimation(timeline);
    std::vector<GameObject*> objects{ground.get(), caster.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(litShader);
    renderer.SetDepthShader(depthShader);
    renderer.SetAmbientColor({0.30f, 0.30f, 0.40f});
    renderer.AddLight({{2.5f, 5.0f, 2.5f}, {1.0f, 1.0f, 1.0f}, 3.0f});

    Engine::Rendering::GLShadowMapper mapper(gl);
    Engine::Rendering::ShadowMapperConfig config;
    config.shadowMapSize = 2048;
    config.numCascades = 1;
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

    skin->ScrubTo(0.0f);
    const auto lit = draw(false);
    const auto bindShaded = draw(true);
    skin->ScrubTo(1.0f);
    const auto scrubbedShaded = draw(true);

    EXPECT_GT(static_cast<int>(lit[0]), 40)
        << "unshadowed receiver pixel unexpectedly dark (" << (int)lit[0] << ")";
    EXPECT_LT(static_cast<int>(bindShaded[0]), static_cast<int>(lit[0]) - 20)
        << "bind-pose caster must shadow the receiver: shaded="
        << (int)bindShaded[0] << " lit=" << (int)lit[0];
    EXPECT_GT(static_cast<int>(scrubbedShaded[0]),
              static_cast<int>(bindShaded[0]) + 20)
        << "scrubbed caster must move its shadow off the receiver: scrubbed="
        << (int)scrubbedShaded[0] << " bind=" << (int)bindShaded[0];

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &fboColor);
    gl.DeleteRenderbuffers(1, &fboDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

} // namespace

// Transmission pre-pass verification: a black transmissive triangle in
// front of a white backdrop must show the backdrop through the
// transmission framebuffer (factor 1), and go dark when the binding's
// transmission factor is 0 (control).

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include "SkinningPixelRig.h"

#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/IGraphicsFactory.h"
#include "Engine/Core/IRenderContext.h"
#include "Engine/Core/RHI/MeshGpuResource.h"
#include "Engine/Core/RHI/MeshRenderer.h"
#include "Engine/Core/RenderResources/Shader.h"
#include "Engine/Core/Renderer/Mesh.h"
#include "Engine/Core/Renderer/PerspectiveCamera.h"
#include "Engine/OpenGL/OpenGLContext.h"
#include "Engine/OpenGL/OpenGLGraphicsFactory.h"
#include "AssetImport/MaterialRuntimeBinding.h"

#include <gtest/gtest.h>

#include <array>
#include <memory>
#include <vector>

namespace {

using Engine::GameObject;
using Engine::Mesh;
using Engine::MeshComponent;
using Engine::MeshRenderer;
using Engine::PerspectiveCamera;

constexpr int kSize = 64;

std::shared_ptr<Mesh> MakeTriangle(float x0, float y0, float x1,
                                   float y1, float x2, float y2) {
    std::vector<Engine::Vertex3D> verts;
    for (const auto& [x, y] : std::array<std::pair<float, float>, 3>{
             {{x0, y0}, {x1, y1}, {x2, y2}}}) {
        Engine::Vertex3D v;
        v.position = {x, y, 0};
        v.normal = {0, 0, 1};
        v.texCoord = {0, 0};
        verts.push_back(v);
    }
    return std::make_shared<Mesh>(verts, std::vector<uint32_t>{0, 1, 2});
}

TEST(TransmissionPixelTest, TransmissiveSurfaceShowsBackdrop) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "TransmissionPixel", nullptr, nullptr);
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

    // White backdrop at z=-2 (component color, no binding).
    auto backdrop = std::make_shared<GameObject>("Backdrop");
    backdrop->GetTransform().SetPosition(0, 0, -2);
    auto* backMc = backdrop->AddComponent<MeshComponent>();
    backMc->SetMesh(MakeTriangle(-3, -3, 3, -3, 0, 3));
    backMc->m_Color = {1.0f, 1.0f, 1.0f, 1.0f};

    // Black transmissive triangle at z=0 with a bound material.
    auto front = std::make_shared<GameObject>("Transmissive");
    auto* frontMc = front->AddComponent<MeshComponent>();
    auto frontMesh = MakeTriangle(-1, -1, 1, -1, 0, 1);
    frontMc->SetMesh(frontMesh);
    frontMc->m_Color = {0.0f, 0.0f, 0.0f, 1.0f};

    std::vector<GameObject*> objects{backdrop.get(), front.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(shader);
    renderer.SetAmbientColor({1.0f, 1.0f, 1.0f});
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    // Replicate the renderer's legacy resource key for the front mesh.
    const auto& frontVerts = frontMesh->GetVertices();
    const auto& frontIndices = frontMesh->GetIndices();
    Engine::MeshGpuSpan span;
    span.firstIndex = 0;
    span.indexCount = static_cast<uint32_t>(frontIndices.size());
    span.materialIndex = 0xFFFFFFFFu;
    const std::vector<uint8_t> flags(frontVerts.size(), 0x07);
    Engine::MeshGpuResourceKey key;
    key.identity = frontMc->GetAssetIdentity();
    key.payloadDigest = Engine::MeshGpuCache::ComputePayloadDigest(
        frontVerts, frontIndices, {span}, flags);

    auto makeBinding = [](float transmission) {
        Engine::AssetImport::MeshMaterialBinding binding;
        binding.firstMaterialAvailable = true;
        Engine::AssetImport::MaterialBindingEntry entry;
        entry.available = true;
        entry.material.baseColorFactor[0] = 0.0f;
        entry.material.baseColorFactor[1] = 0.0f;
        entry.material.baseColorFactor[2] = 0.0f;
        entry.material.baseColorFactor[3] = 1.0f;
        entry.material.transmissionFactor = transmission;
        entry.material.roughnessFactor = 0.0f; // lod 0: exact texel
        entry.material.doubleSided = true;
        binding.slotCount = 1;
        binding.slots.push_back(entry);
        return std::make_shared<
            const Engine::AssetImport::MeshMaterialBinding>(binding);
    };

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

    renderer.SetMeshMaterialBinding(key, makeBinding(1.0f));
    const auto transmitted = drawCenter();

    renderer.SetMeshMaterialBinding(key, makeBinding(0.0f));
    const auto opaque = drawCenter();

    EXPECT_GT(static_cast<int>(transmitted[0]), 120)
        << "transmissive center must show the white backdrop through the "
           "transmission frame, got R=" << (int)transmitted[0];
    EXPECT_LT(static_cast<int>(opaque[0]), 60)
        << "opaque black center must stay dark (control), got R="
        << (int)opaque[0];

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &fboColor);
    gl.DeleteRenderbuffers(1, &fboDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

// Same scene through ExtractScene -> ExecuteRenderPackets: the snapshot
// path must run its own transmission pre-pass over the packets.
TEST(TransmissionPixelTest, TransmissiveSnapshotShowsBackdrop) {
    if (!glfwInit()) GTEST_SKIP() << "glfwInit failed; pixel test did not run";
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    GLFWwindow* window =
        glfwCreateWindow(kSize, kSize, "TransmissionSnapshot", nullptr, nullptr);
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

    auto backdrop = std::make_shared<GameObject>("Backdrop");
    backdrop->GetTransform().SetPosition(0, 0, -2);
    auto* backMc = backdrop->AddComponent<MeshComponent>();
    backMc->SetMesh(MakeTriangle(-3, -3, 3, -3, 0, 3));
    backMc->m_Color = {1.0f, 1.0f, 1.0f, 1.0f};

    auto front = std::make_shared<GameObject>("Transmissive");
    auto* frontMc = front->AddComponent<MeshComponent>();
    auto frontMesh = MakeTriangle(-1, -1, 1, -1, 0, 1);
    frontMc->SetMesh(frontMesh);
    frontMc->m_Color = {0.0f, 0.0f, 0.0f, 1.0f};

    std::vector<GameObject*> objects{backdrop.get(), front.get()};

    MeshRenderer renderer(*factory, *context);
    renderer.SetShader(shader);
    renderer.SetAmbientColor({1.0f, 1.0f, 1.0f});
    Engine::RHI::MeshSlotMap slots(64);
    renderer.SetMeshSlotMap(&slots);
    PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0, 0, 6});
    camera.LookAt({0, 0, 0});
    renderer.SetCamera(&camera);

    const auto& frontVerts = frontMesh->GetVertices();
    const auto& frontIndices = frontMesh->GetIndices();
    Engine::MeshGpuSpan span;
    span.firstIndex = 0;
    span.indexCount = static_cast<uint32_t>(frontIndices.size());
    span.materialIndex = 0xFFFFFFFFu;
    const std::vector<uint8_t> flags(frontVerts.size(), 0x07);
    Engine::MeshGpuResourceKey key;
    key.identity = frontMc->GetAssetIdentity();
    key.payloadDigest = Engine::MeshGpuCache::ComputePayloadDigest(
        frontVerts, frontIndices, {span}, flags);

    Engine::AssetImport::MeshMaterialBinding binding;
    binding.firstMaterialAvailable = true;
    Engine::AssetImport::MaterialBindingEntry entry;
    entry.available = true;
    entry.material.baseColorFactor[3] = 1.0f;
    entry.material.roughnessFactor = 0.0f;
    entry.material.transmissionFactor = 1.0f;
    entry.material.doubleSided = true;
    binding.slotCount = 1;
    binding.slots.push_back(entry);
    renderer.SetMeshMaterialBinding(
        key, std::make_shared<
                 const Engine::AssetImport::MeshMaterialBinding>(binding));

    glfwMakeContextCurrent(window);
    Engine::RHI::SceneExtraction extraction;
    renderer.ExtractScene(objects, extraction);
    ASSERT_EQ(extraction.packets.size(), 2u);

    gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
    gl.Viewport(0, 0, kSize, kSize);
    gl.ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    gl.ClearDepth(0.0);
    gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    gl.Enable(GL_DEPTH_TEST);
    gl.DepthFunc(GL_GREATER);
    renderer.ExecuteRenderPackets(extraction);
    gl.Finish();
    std::array<uint8_t, 4> out{0, 0, 0, 0};
    gl.ReadPixels(kSize / 2, kSize / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE,
                  out.data());
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);

    EXPECT_GT(static_cast<int>(out[0]), 120)
        << "snapshot transmissive center must show the white backdrop, got R="
        << (int)out[0];

    gl.DeleteFramebuffers(1, &fbo);
    gl.DeleteTextures(1, &fboColor);
    gl.DeleteRenderbuffers(1, &fboDepth);
    glfwDestroyWindow(window);
    glfwTerminate();
}

} // namespace

// GL46 graphics execution layer (9.242): a registered shader pair
// compiles at CreateGraphicsPSO, SetPipelineState binds it, and
// Draw(3) issues a real glDrawArrays whose output is pixel-visible.
// Unregistered pairs compile to program=0 and draw nothing (no
// crash); a stub device (no GL context) is likewise safe.

#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include "Engine/Core/IGraphicsFactory.h"
#include "Engine/Core/IRenderContext.h"
#include "Engine/Core/RHI/GL46AZDODevice.h"
#include "Engine/Core/RHI/MeshRenderer.h"
#include "Engine/Core/GameObject/GameObject.h"
#include "Engine/Core/GameObject/MeshComponent.h"
#include "Engine/Core/RenderResources/Shader.h"
#include "Engine/Core/RHI/IRHICommandList.h"
#include "Engine/Core/RHI/PSOCache.h"
#include "Engine/Core/RHI/PSODesc.h"
#include "Engine/Rendering/GPUParticleSystem.h"
#include "Engine/Rendering/GLShadowMapper.h"
#include "Engine/Rendering/DebugDraw/OpenGL/OpenGL46DebugDrawRenderer.h"
#include "Engine/Rendering/DebugDraw/Physics/PhysicsDebugDrawAdapter2D.h"
#include "Engine/Rendering/DebugDraw/Physics/PhysicsDebugDrawAdapter3D.h"
#include "Engine/Rendering/DeferredLightingPass.h"
#include "Engine/Rendering/PostProcessPipeline.h"
#include "Engine/OpenGL/OpenGLContext.h"
#include "Engine/OpenGL/OpenGLGraphicsFactory.h"

#include <gtest/gtest.h>

#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <array>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

namespace {

using namespace Engine;
using namespace Engine::RHI;

constexpr int kSize = 128;

struct Gl46Fixture {
    GLFWwindow* window = nullptr;
    std::unique_ptr<OpenGLGraphicsFactory> factory;
    std::unique_ptr<IRenderContext> context;
    // unique_ptr so Teardown can destroy the device (its Shutdown
    // deletes GL programs through m_GL) BEFORE the context dies.
    std::unique_ptr<GL46Device> device;
    GladGLContext* gl = nullptr;
    uint32_t fbo = 0;
    uint32_t colorTex = 0;

    bool Setup() {
        if (!glfwInit()) return false;
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        window = glfwCreateWindow(kSize, kSize, "GL46Graphics", nullptr, nullptr);
        if (!window) return false;
        glfwMakeContextCurrent(window);
        factory = std::make_unique<OpenGLGraphicsFactory>();
        context = factory->CreateRenderContext(static_cast<void*>(window));
        if (!context) return false;
        glfwMakeContextCurrent(window);
        context->Init();
        context->OnResize(kSize, kSize);
        gl = &static_cast<OpenGLContext&>(*context).GetGL();
        // PSOCache is process-global but GL programs are per-context:
        // drop entries from any previous fixture's context.
        RHI::PSOCache::Get().Clear();
        device = std::make_unique<GL46Device>();
        if (!device->InitializeWithGLContext(gl, kSize, kSize)) return false;

        gl->GenTextures(1, &colorTex);
        gl->BindTexture(GL_TEXTURE_2D, colorTex);
        gl->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kSize, kSize, 0, GL_RGBA,
                       GL_UNSIGNED_BYTE, nullptr);
        gl->GenFramebuffers(1, &fbo);
        gl->BindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                 GL_TEXTURE_2D, colorTex, 0);
        return gl->CheckFramebufferStatus(GL_FRAMEBUFFER) ==
               GL_FRAMEBUFFER_COMPLETE;
    }

    void Teardown() {
        device.reset(); // Shutdown deletes programs via m_GL first
        if (gl) {
            gl->DeleteFramebuffers(1, &fbo);
            gl->DeleteTextures(1, &colorTex);
        }
        context.reset();
        factory.reset();
        if (window) {
            glfwDestroyWindow(window);
            window = nullptr;
        }
        glfwTerminate();
    }

    std::vector<uint8_t> ReadCenter() { return ReadPixel(kSize / 2, kSize / 2); }

    std::vector<uint8_t> ReadPixel(int x, int y) {
        std::vector<uint8_t> px(4, 0);
        gl->BindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl->ReadBuffer(GL_COLOR_ATTACHMENT0);
        gl->ReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        return px;
    }

    void ClearBlack() {
        gl->BindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl->Viewport(0, 0, kSize, kSize);
        gl->ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        gl->Clear(GL_COLOR_BUFFER_BIT);
    }
};

class GL46GraphicsTest : public ::testing::Test {
protected:
    void SetUp() override {
        teardownNeeded_ = true;
        if (!fixture_.Setup()) {
            GTEST_SKIP() << "GL 4.6 context unavailable; graphics test skipped";
        }
    }
    void TearDown() override {
        if (teardownNeeded_) fixture_.Teardown();
    }
    Gl46Fixture fixture_;
    bool teardownNeeded_ = false;
};

GraphicsPSODesc ProbeDesc() {
    GraphicsPSODesc desc = GraphicsPSODesc::DefaultUI();
    desc.vertexShader = SID("gl46_probe_vs");
    desc.pixelShader = SID("gl46_probe_ps");
    desc.depthStencil.depthTest = false;
    desc.depthStencil.depthWrite = false;
    desc.rasterizer.cullMode = CullMode::None;
    return desc;
}

} // namespace

TEST_F(GL46GraphicsTest, RegisteredPairCompilesAndDraws) {
    auto pso = fixture_.device->CreateGraphicsPSO(ProbeDesc());
    ASSERT_NE(pso, nullptr);
    auto* glPso = dynamic_cast<GL46PipelineState*>(pso.get());
    ASSERT_NE(glPso, nullptr);
    ASSERT_NE(glPso->program, 0u) << "probe pair must compile from embedded sources";

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetPipelineState(pso.get());
    cmd->Draw(3, 0);
    cmd->End();
    fixture_.gl->Finish();

    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_GT(px[0], 250) << "center R expected ~255, got " << (int)px[0];
    EXPECT_NEAR(px[1], 64, 3) << "center G expected ~64 (0.25), got " << (int)px[1];
    EXPECT_LT(px[2], 8) << "center B expected ~0, got " << (int)px[2];
}

TEST_F(GL46GraphicsTest, UnregisteredPairDrawsNothingSafely) {
    GraphicsPSODesc desc = ProbeDesc();
    desc.vertexShader = SID("gl46_nope_vs");
    desc.pixelShader = SID("gl46_nope_ps");
    auto pso = fixture_.device->CreateGraphicsPSO(desc);
    ASSERT_NE(pso, nullptr);
    auto* glPso = dynamic_cast<GL46PipelineState*>(pso.get());
    ASSERT_NE(glPso, nullptr);
    EXPECT_EQ(glPso->program, 0u);

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetPipelineState(pso.get());
    cmd->Draw(3, 0);
    cmd->End();
    fixture_.gl->Finish();

    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_EQ(px[0], 0);
    EXPECT_EQ(px[1], 0);
    EXPECT_EQ(px[2], 0);
}

namespace {

using namespace Engine;
using namespace Engine::RHI;

GraphicsPSODesc TriDesc() {
    GraphicsPSODesc desc = GraphicsPSODesc::DefaultUI();
    desc.vertexShader = SID("gl46_tri_vs");
    desc.pixelShader = SID("gl46_tri_ps");
    desc.depthStencil.depthTest = false;
    desc.depthStencil.depthWrite = false;
    desc.rasterizer.cullMode = CullMode::None;
    desc.vertexInput.buffers.push_back(
        RHI::VertexBufferBinding{0, 28u, RHI::VertexInputRate::Vertex});
    desc.vertexInput.attributes.push_back(
        RHI::VertexInputAttribute{0, 0, RHI::Format::RGB32_Float, 0});
    desc.vertexInput.attributes.push_back(
        RHI::VertexInputAttribute{1, 0, RHI::Format::RGBA32_Float, 12});
    return desc;
}

struct TriBuffers {
    std::shared_ptr<IRHIBuffer> vertices;
    std::shared_ptr<IRHIBuffer> indices;
};

TriBuffers MakeTriBuffers(GL46Device& device) {
    // Interleaved pos(3)+color(4) floats; big triangle covering center.
    // Center barycentric weights are (.25,.25,.5) -> (64,64,128).
    const float verts[] = {
        -0.8f, -0.8f, 0.0f, 1, 0, 0, 1,
         0.8f, -0.8f, 0.0f, 0, 1, 0, 1,
         0.0f,  0.8f, 0.0f, 0, 0, 1, 1,
    };
    const uint32_t indices[] = {0, 1, 2};
    RHIBufferDesc vbDesc;
    vbDesc.size = sizeof(verts);
    vbDesc.memoryUsage = MemoryUsage::CPU_To_GPU;
    vbDesc.initialData = verts;
    RHIBufferDesc ibDesc;
    ibDesc.size = sizeof(indices);
    ibDesc.memoryUsage = MemoryUsage::CPU_To_GPU;
    ibDesc.initialData = indices;
    return {device.CreateBuffer(vbDesc), device.CreateBuffer(ibDesc)};
}

void ExpectCenter(const std::vector<uint8_t>& px, int r, int g, int b) {
    EXPECT_NEAR(px[0], r, 8) << "R got " << (int)px[0];
    EXPECT_NEAR(px[1], g, 8) << "G got " << (int)px[1];
    EXPECT_NEAR(px[2], b, 8) << "B got " << (int)px[2];
}

} // namespace

TEST_F(GL46GraphicsTest, IndexedTriangleInterpolatesVertexColors) {
    auto pso = fixture_.device->CreateGraphicsPSO(TriDesc());
    ASSERT_NE(pso, nullptr);
    auto* glPso = dynamic_cast<GL46PipelineState*>(pso.get());
    ASSERT_NE(glPso, nullptr);
    ASSERT_NE(glPso->program, 0u);
    TriBuffers bufs = MakeTriBuffers(*fixture_.device);
    ASSERT_NE(bufs.vertices, nullptr);
    ASSERT_NE(bufs.indices, nullptr);

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetPipelineState(pso.get());
    cmd->SetVertexBuffer(0, bufs.vertices.get(), 28, 0);
    cmd->SetIndexBuffer(bufs.indices.get(), 0);
    cmd->DrawIndexed(3, 0, 0);
    cmd->End();
    fixture_.gl->Finish();

    ExpectCenter(fixture_.ReadCenter(), 64, 64, 128);
}

TEST_F(GL46GraphicsTest, NonIndexedDrawUsesSameLayout) {
    auto pso = fixture_.device->CreateGraphicsPSO(TriDesc());
    ASSERT_NE(pso, nullptr);
    TriBuffers bufs = MakeTriBuffers(*fixture_.device);
    ASSERT_NE(bufs.vertices, nullptr);

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetPipelineState(pso.get());
    cmd->SetVertexBuffer(0, bufs.vertices.get(), 28, 0);
    cmd->Draw(3, 0);
    cmd->End();
    fixture_.gl->Finish();

    ExpectCenter(fixture_.ReadCenter(), 64, 64, 128);
}

TEST_F(GL46GraphicsTest, IndirectIndexedDrawAndOffset) {
    auto pso = fixture_.device->CreateGraphicsPSO(TriDesc());
    ASSERT_NE(pso, nullptr);
    TriBuffers bufs = MakeTriBuffers(*fixture_.device);
    ASSERT_NE(bufs.vertices, nullptr);
    ASSERT_NE(bufs.indices, nullptr);

    // Indirect args: [indexCount, instanceCount, firstIndex, baseVertex,
    // firstInstance]; a garbage prefix struct proves offset semantics.
    const uint32_t argsData[] = {
        999, 999, 999, 999, 999, // padding (offset 20 skips this)
        3, 1, 0, 0, 0,           // the real draw
    };
    RHIBufferDesc abDesc;
    abDesc.size = sizeof(argsData);
    abDesc.memoryUsage = MemoryUsage::CPU_To_GPU;
    abDesc.initialData = argsData;
    auto argsBuffer = fixture_.device->CreateBuffer(abDesc);
    ASSERT_NE(argsBuffer, nullptr);

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetPipelineState(pso.get());
    cmd->SetVertexBuffer(0, bufs.vertices.get(), 28, 0);
    cmd->SetIndexBuffer(bufs.indices.get(), 0);
    cmd->DrawIndexedIndirect(argsBuffer.get(), 20);
    cmd->End();
    fixture_.gl->Finish();

    ExpectCenter(fixture_.ReadCenter(), 64, 64, 128);
}

TEST_F(GL46GraphicsTest, MissingIndexBufferSkipsDrawSafely) {
    auto pso = fixture_.device->CreateGraphicsPSO(TriDesc());
    ASSERT_NE(pso, nullptr);
    TriBuffers bufs = MakeTriBuffers(*fixture_.device);
    ASSERT_NE(bufs.vertices, nullptr);

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetPipelineState(pso.get());
    cmd->SetVertexBuffer(0, bufs.vertices.get(), 28, 0);
    cmd->DrawIndexed(3, 0, 0); // no index buffer bound: must skip, not crash
    cmd->End();
    fixture_.gl->Finish();

    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_EQ(px[0], 0);
    EXPECT_EQ(px[1], 0);
    EXPECT_EQ(px[2], 0);
}

TEST_F(GL46GraphicsTest, TextureSampleDrawsCenterTexel) {
    GraphicsPSODesc desc = GraphicsPSODesc::DefaultUI();
    desc.vertexShader = SID("gl46_tex_vs");
    desc.pixelShader = SID("gl46_tex_ps");
    desc.depthStencil.depthTest = false;
    desc.depthStencil.depthWrite = false;
    desc.rasterizer.cullMode = CullMode::None;
    auto pso = fixture_.device->CreateGraphicsPSO(desc);
    ASSERT_NE(pso, nullptr);
    ASSERT_NE(dynamic_cast<GL46PipelineState*>(pso.get())->program, 0u);

    // 2x2 RGBA8, rows bottom-up: red/green bottom, blue/white top.
    const uint8_t texels[16] = {
        255, 0, 0, 255,   0, 255, 0, 255,
        0, 0, 255, 255,   255, 255, 255, 255,
    };
    TextureDesc td;
    td.width = 2;
    td.height = 2;
    td.format = Format::RGBA8_UNorm;
    td.initialData = texels;
    auto texture = fixture_.device->CreateTexture(td);
    ASSERT_NE(texture, nullptr);
    EXPECT_EQ(texture->GetWidth(), 2u);
    EXPECT_EQ(texture->GetHeight(), 2u);
    auto* glTex = dynamic_cast<GL46Texture*>(texture.get());
    ASSERT_NE(glTex, nullptr);
    ASSERT_NE(glTex->GetGLHandle(), 0u);
    fixture_.gl->TextureParameteri(glTex->GetGLHandle(), GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    fixture_.gl->TextureParameteri(glTex->GetGLHandle(), GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetPipelineState(pso.get());
    cmd->SetShaderResource(1, 0, texture.get());
    cmd->Draw(3, 0);
    cmd->End();
    fixture_.gl->Finish();

    // Center fragment samples (0.5,0.5) -> texel (1,1) = white.
    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_GT(px[0], 250) << "R got " << (int)px[0];
    EXPECT_GT(px[1], 250) << "G got " << (int)px[1];
    EXPECT_GT(px[2], 250) << "B got " << (int)px[2];
}

TEST_F(GL46GraphicsTest, UboBindDrivesFragmentColor) {
    GraphicsPSODesc desc = GraphicsPSODesc::DefaultUI();
    desc.vertexShader = SID("gl46_ubo_vs");
    desc.pixelShader = SID("gl46_ubo_ps");
    desc.depthStencil.depthTest = false;
    desc.depthStencil.depthWrite = false;
    desc.rasterizer.cullMode = CullMode::None;
    auto pso = fixture_.device->CreateGraphicsPSO(desc);
    ASSERT_NE(pso, nullptr);
    ASSERT_NE(dynamic_cast<GL46PipelineState*>(pso.get())->program, 0u);

    RHIBufferDesc bd;
    bd.size = 16;
    bd.memoryUsage = MemoryUsage::CPU_To_GPU;
    auto buffer = fixture_.device->CreateBuffer(bd);
    ASSERT_NE(buffer, nullptr);
    void* mapped = buffer->GetMappedPtr();
    ASSERT_NE(mapped, nullptr);
    const float color[4] = {0.0f, 1.0f, 0.5f, 1.0f};
    std::memcpy(mapped, color, sizeof(color));

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetPipelineState(pso.get());
    cmd->SetConstantBuffer(0, 0, buffer.get(), 0, sizeof(color));
    cmd->Draw(3, 0);
    cmd->End();
    fixture_.gl->Finish();

    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_LT(px[0], 8) << "R got " << (int)px[0];
    EXPECT_GT(px[1], 250) << "G got " << (int)px[1];
    EXPECT_NEAR(px[2], 128, 4) << "B got " << (int)px[2];
}

TEST_F(GL46GraphicsTest, DeferredPairCompilesAndPassExecutes) {
    // The real deferred_light.frag must link against the registered
    // fullscreen VS (varying names must match).
    GraphicsPSODesc desc = GraphicsPSODesc::DefaultUI();
    desc.vertexShader = SID("deferred_lighting_vs");
    desc.pixelShader = SID("deferred_lighting_ps");
    desc.blend.enable = false;
    desc.depthStencil.depthTest = false;
    desc.depthStencil.depthWrite = false;
    desc.rasterizer.cullMode = CullMode::None;
    auto pso = fixture_.device->CreateGraphicsPSO(desc);
    ASSERT_NE(pso, nullptr);
    auto* glPso = dynamic_cast<GL46PipelineState*>(pso.get());
    ASSERT_NE(glPso, nullptr);
    ASSERT_NE(glPso->program, 0u)
        << "deferred_lighting pair must compile/link from embedded sources";

    // The pass initializes (PSO + UBO allocator) and executes a draw
    // without crashing (GBuffer samplers unbound here: GL yields
    // black texels; pixel content is a later slice's concern).
    Rendering::DeferredLightingPass pass;
    ASSERT_TRUE(pass.Initialize(*fixture_.device));
    Rendering::GPULight light{};
    light.direction = Engine::Vec3(0.0f, -1.0f, 0.0f);
    light.color = Engine::Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    light.type = static_cast<uint32_t>(Rendering::LightType::Directional);

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    pass.Execute(*cmd, &light, 1, nullptr);
    cmd->End();
    fixture_.gl->Finish();
    EXPECT_EQ(fixture_.gl->GetError(), GL_NO_ERROR);
}

TEST_F(GL46GraphicsTest, PostProcessProgramsCompile) {
    Rendering::PostProcessPipeline pipeline;
    ASSERT_TRUE(pipeline.Initialize(*fixture_.device));
    const Rendering::PostProcessEffect effects[] = {
        Rendering::PostProcessEffect::Bloom_Downsample,
        Rendering::PostProcessEffect::Bloom_Upsample,
        Rendering::PostProcessEffect::Bloom_Composite,
        Rendering::PostProcessEffect::ToneMapping,
        Rendering::PostProcessEffect::FXAA,
        Rendering::PostProcessEffect::DepthOfField,
    };
    for (auto effect : effects) {
        auto* pso = pipeline.GetPSO(effect);
        ASSERT_NE(pso, nullptr) << "effect " << static_cast<int>(effect);
        auto* glPso = dynamic_cast<GL46PipelineState*>(pso);
        ASSERT_NE(glPso, nullptr);
        ASSERT_NE(glPso->program, 0u)
            << "effect " << static_cast<int>(effect) << " must compile from embedded sources";
    }
    EXPECT_EQ(pipeline.GetPSO(Rendering::PostProcessEffect::ColorGrading), nullptr);
}

TEST_F(GL46GraphicsTest, ToneMappingMatchesAcesCurve) {
    Rendering::PostProcessPipeline pipeline;
    ASSERT_TRUE(pipeline.Initialize(*fixture_.device));

    // Constant HDR gray 128/255 through ACES + gamma(2.2).
    const uint8_t texels[16] = {
        128, 128, 128, 255, 128, 128, 128, 255,
        128, 128, 128, 255, 128, 128, 128, 255,
    };
    TextureDesc td;
    td.width = 2;
    td.height = 2;
    td.format = Format::RGBA8_UNorm;
    td.initialData = texels;
    auto hdr = fixture_.device->CreateTexture(td);
    ASSERT_NE(hdr, nullptr);
    ASSERT_NE(dynamic_cast<GL46Texture*>(hdr.get())->GetGLHandle(), 0u);

    Rendering::PostProcessUBO params; // defaults: exposure 1, gamma 2.2, grading neutral
    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    pipeline.UploadParams(*cmd, params);
    cmd->SetShaderResource(0, 0, hdr.get());
    Rendering::ExecuteToneMapping(
        *cmd, pipeline.GetPSO(Rendering::PostProcessEffect::ToneMapping),
        params.exposure, params.gamma);
    cmd->End();
    fixture_.gl->Finish();

    const double x = 128.0 / 255.0;
    const double aces = (x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14);
    const int expected = static_cast<int>(std::pow(aces, 1.0 / 2.2) * 255.0 + 0.5);
    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_NEAR(px[0], expected, 3) << "R got " << (int)px[0] << " want " << expected;
    EXPECT_NEAR(px[1], expected, 3) << "G got " << (int)px[1];
    EXPECT_NEAR(px[2], expected, 3) << "B got " << (int)px[2];
}

TEST_F(GL46GraphicsTest, DeferredEmissiveOnlyPixel) {
    Rendering::DeferredLightingPass pass;
    ASSERT_TRUE(pass.Initialize(*fixture_.device));

    auto makeTex = [&](Format fmt, const void* data) {
        TextureDesc td;
        td.width = 8;
        td.height = 8;
        td.format = fmt;
        td.initialData = data;
        return fixture_.device->CreateTexture(td);
    };
    std::vector<uint8_t> albedo(8 * 8 * 4, 255); // white, ao alpha=1
    std::vector<uint8_t> emissive(8 * 8 * 4, 0);
    std::vector<uint8_t> normal(8 * 8 * 4);
    for (int i = 0; i < 64; ++i) {
        emissive[i * 4 + 1] = 255; // pure green
        emissive[i * 4 + 3] = 255;
        normal[i * 4 + 0] = 128;
        normal[i * 4 + 1] = 128;
        normal[i * 4 + 2] = 128; // roughness 0.5
        normal[i * 4 + 3] = 128;
    }
    std::vector<float> depth(64, 0.5f);
    auto tAlbedo = makeTex(Format::RGBA8_UNorm, albedo.data());
    auto tNormal = makeTex(Format::RGBA8_UNorm, normal.data());
    auto tEmissive = makeTex(Format::RGBA8_UNorm, emissive.data());
    auto tDepth = makeTex(Format::D32_Float, depth.data());
    ASSERT_NE(dynamic_cast<GL46Texture*>(tDepth.get())->GetGLHandle(), 0u);

    Rendering::GPULight light{};
    light.position = Engine::Vec3(0.0f, 0.0f, 5.0f);
    light.direction = Engine::Vec3(0.0f, -1.0f, 0.0f);
    light.color = Engine::Vec4(1.0f, 1.0f, 1.0f, 0.0f); // intensity 0
    light.range = 10.0f;
    light.type = 1; // Point (no CSM sampling on this path)

    const float identity[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetShaderResource(1, 0, tAlbedo.get());
    cmd->SetShaderResource(1, 1, tNormal.get());
    cmd->SetShaderResource(1, 2, tEmissive.get());
    cmd->SetShaderResource(1, 3, tDepth.get());
    cmd->SetGraphicsVec3("u_ViewPos", 0.0f, 0.0f, 5.0f);
    cmd->SetGraphicsVec3("u_AmbientColor", 0.0f, 0.0f, 0.0f);
    cmd->SetGraphicsMat4("u_View", identity);
    cmd->SetGraphicsMat4("u_Proj", identity);
    cmd->SetGraphicsMat4("u_InvProj", identity);
    pass.Execute(*cmd, &light, 1, nullptr);
    cmd->End();
    fixture_.gl->Finish();

    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_LT(px[0], 8) << "R got " << (int)px[0];
    EXPECT_GT(px[1], 250) << "G got " << (int)px[1];
    EXPECT_LT(px[2], 8) << "B got " << (int)px[2];
}

TEST_F(GL46GraphicsTest, DeferredDirectionalLightPixel) {
    Rendering::DeferredLightingPass pass;
    ASSERT_TRUE(pass.Initialize(*fixture_.device));

    auto makeTex = [&](Format fmt, const void* data, uint32_t layers = 1) {
        TextureDesc td;
        td.width = 8;
        td.height = 8;
        td.arrayLayers = layers;
        td.format = fmt;
        td.initialData = data;
        return fixture_.device->CreateTexture(td);
    };
    std::vector<uint8_t> albedo(8 * 8 * 4, 255);
    std::vector<uint8_t> emissive(8 * 8 * 4, 0);
    std::vector<uint8_t> normalRough(8 * 8 * 4);
    for (int i = 0; i < 64; ++i) {
        // Octahedral-encoded up normal (0,1,0) -> rg=(128,255); roughness .502
        normalRough[i * 4 + 0] = 128;
        normalRough[i * 4 + 1] = 255;
        normalRough[i * 4 + 2] = 128;
        normalRough[i * 4 + 3] = 255;
    }
    std::vector<float> depth(64, 0.5f);
    std::vector<float> shadowDepth(64, 1.0f); // layer 0: fully lit
    auto tAlbedo = makeTex(Format::RGBA8_UNorm, albedo.data());
    auto tNormal = makeTex(Format::RGBA8_UNorm, normalRough.data());
    auto tEmissive = makeTex(Format::RGBA8_UNorm, emissive.data());
    auto tDepth = makeTex(Format::D32_Float, depth.data());
    auto tShadow = makeTex(Format::D32_Float, shadowDepth.data(), 4);
    ASSERT_NE(dynamic_cast<GL46Texture*>(tShadow.get())->GetGLHandle(), 0u);

    Rendering::GPULight light{};
    light.direction = Engine::Vec3(0.0f, -1.0f, 0.0f); // L = (0,1,0) after negation
    light.color = Engine::Vec4(1.0f, 0.0f, 0.0f, 1.0f);
    light.type = 0; // Directional

    Rendering::CSMUBOData csm{};
    csm.cascades[0].splitDepth = 1000000.0f;
    csm.cascadeCount = 1;
    csm.shadowMapSize = 1024.0f;
    csm.shadowBias = 0.005f;

    const float identity[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetShaderResource(1, 0, tAlbedo.get());
    cmd->SetShaderResource(1, 1, tNormal.get());
    cmd->SetShaderResource(1, 2, tEmissive.get());
    cmd->SetShaderResource(1, 3, tDepth.get());
    cmd->SetShaderResource(1, 4, tShadow.get());
    cmd->SetGraphicsVec3("u_ViewPos", 0.0f, 0.0f, 5.0f);
    cmd->SetGraphicsVec3("u_AmbientColor", 0.0f, 0.0f, 0.0f);
    cmd->SetGraphicsMat4("u_View", identity);
    cmd->SetGraphicsMat4("u_Proj", identity);
    cmd->SetGraphicsMat4("u_InvProj", identity);
    pass.Execute(*cmd, &light, 1, &csm);
    cmd->End();
    fixture_.gl->Finish();

    // Independent C++ mirror of the FS math at the center fragment.
    const double uvx = 64.5 / 128.0, uvy = 64.5 / 128.0;
    const double wx = uvx * 2.0 - 1.0, wy = uvy * 2.0 - 1.0; // depth .5 -> ndc z 0
    double N[3] = {128.0 / 255.0 * 2.0 - 1.0, 1.0, 0.0};
    N[2] = 1.0 - std::abs(N[0]) - std::abs(N[1]);
    const double nLen = std::sqrt(N[0] * N[0] + N[1] * N[1] + N[2] * N[2]);
    N[0] /= nLen; N[1] /= nLen; N[2] /= nLen;
    double V[3] = {-wx, -wy, 5.0};
    const double vLen = std::sqrt(V[0] * V[0] + V[1] * V[1] + V[2] * V[2]);
    V[0] /= vLen; V[1] /= vLen; V[2] /= vLen;
    const double L[3] = {0.0, 1.0, 0.0};
    double H[3] = {V[0] + L[0], V[1] + L[1], V[2] + L[2]};
    const double hLen = std::sqrt(H[0] * H[0] + H[1] * H[1] + H[2] * H[2]);
    H[0] /= hLen; H[1] /= hLen; H[2] /= hLen;
    const double roughness = 128.0 / 255.0;
    const double a = roughness * roughness;
    const double ndh = std::max(N[0] * H[0] + N[1] * H[1] + N[2] * H[2], 0.0);
    const double denom = ndh * ndh * (a * a - 1.0) + 1.0;
    const double ndf = a * a / (3.141592653589793 * denom * denom);
    const double r_ = roughness + 1.0;
    const double k = r_ * r_ / 8.0;
    const auto g1 = [k](double v) { return v / (v * (1.0 - k) + k); };
    const double ndv = std::max(N[0] * V[0] + N[1] * V[1] + N[2] * V[2], 0.0);
    const double ndl = std::max(N[0] * L[0] + N[1] * L[1] + N[2] * L[2], 0.0);
    const double G = g1(ndv) * g1(ndl);
    const double hv = std::max(H[0] * V[0] + H[1] * V[1] + H[2] * V[2], 0.0);
    const double F = 0.04 + 0.96 * std::pow(1.0 - hv, 5.0);
    const double spec = ndf * G * F / std::max(4.0 * ndv * ndl, 0.001);
    const double diff = (1.0 - F) * (1.0 / 3.141592653589793);
    const double expectedR = (diff + spec) * ndl * 255.0;

    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_NEAR(px[0], expectedR, 5) << "R got " << (int)px[0] << " want " << expectedR;
    EXPECT_LT(px[1], 8) << "G got " << (int)px[1];
    EXPECT_LT(px[2], 8) << "B got " << (int)px[2];
}

namespace {

std::shared_ptr<IRHITexture> MakeConstantTexture(GL46Device& device, Format fmt,
                                                 const uint8_t* data, uint32_t w,
                                                 uint32_t h) {
    TextureDesc td;
    td.width = w;
    td.height = h;
    td.format = fmt;
    td.initialData = data;
    return device.CreateTexture(td);
}

} // namespace

TEST_F(GL46GraphicsTest, BloomExtractThresholdPixel) {
    Rendering::PostProcessPipeline pipeline;
    ASSERT_TRUE(pipeline.Initialize(*fixture_.device));

    // Bloom Extract has no pipeline slot: create via the registry pair.
    GraphicsPSODesc desc = GraphicsPSODesc::DefaultUI();
    desc.vertexShader = SID("post_fullscreen_vs");
    desc.pixelShader = SID("post_bloom_extract");
    desc.blend.enable = false;
    desc.depthStencil.depthTest = false;
    desc.depthStencil.depthWrite = false;
    desc.rasterizer.cullMode = CullMode::None;
    auto extractPso = fixture_.device->CreateGraphicsPSO(desc);
    ASSERT_NE(dynamic_cast<GL46PipelineState*>(extractPso.get())->program, 0u);

    uint8_t scene[8 * 8 * 4];
    for (int i = 0; i < 64; ++i) {
        scene[i * 4 + 0] = 200;
        scene[i * 4 + 1] = 100;
        scene[i * 4 + 2] = 50;
        scene[i * 4 + 3] = 255;
    }
    auto sceneTex = MakeConstantTexture(*fixture_.device, Format::RGBA8_UNorm,
                                        scene, 8, 8);
    ASSERT_NE(dynamic_cast<GL46Texture*>(sceneTex.get())->GetGLHandle(), 0u);

    Rendering::PostProcessUBO params;
    params.bloomThreshold = 0.25f;
    params.bloomIntensity = 2.0f;

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    pipeline.UploadParams(*cmd, params);
    cmd->SetShaderResource(0, 0, sceneTex.get());
    cmd->SetPipelineState(extractPso.get());
    cmd->Draw(3, 0);
    cmd->End();
    fixture_.gl->Finish();

    const double lum = (200.0 / 255.0) * 0.2126 + (100.0 / 255.0) * 0.7152 +
                       (50.0 / 255.0) * 0.0722;
    const double amount = std::min(1.0, std::max(0.0, lum - 0.25));
    const int wantR = static_cast<int>((200.0 / 255.0) * amount * 2.0 * 255.0 + 0.5);
    const int wantG = static_cast<int>((100.0 / 255.0) * amount * 2.0 * 255.0 + 0.5);
    const int wantB = static_cast<int>((50.0 / 255.0) * amount * 2.0 * 255.0 + 0.5);
    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_NEAR(px[0], wantR, 3) << "R got " << (int)px[0] << " want " << wantR;
    EXPECT_NEAR(px[1], wantG, 3) << "G got " << (int)px[1] << " want " << wantG;
    EXPECT_NEAR(px[2], wantB, 3) << "B got " << (int)px[2] << " want " << wantB;
}

TEST_F(GL46GraphicsTest, FxaaUniformTexturePassesThrough) {
    Rendering::PostProcessPipeline pipeline;
    ASSERT_TRUE(pipeline.Initialize(*fixture_.device));
    auto* pso = pipeline.GetPSO(Rendering::PostProcessEffect::FXAA);
    ASSERT_NE(pso, nullptr);

    uint8_t color[8 * 8 * 4];
    for (int i = 0; i < 64; ++i) {
        color[i * 4 + 0] = 90;
        color[i * 4 + 1] = 140;
        color[i * 4 + 2] = 200;
        color[i * 4 + 3] = 255;
    }
    auto tex = MakeConstantTexture(*fixture_.device, Format::RGBA8_UNorm, color, 8, 8);
    ASSERT_NE(tex, nullptr);

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetShaderResource(0, 0, tex.get());
    cmd->SetGraphicsVec2("u_TexelSize", 1.0f / 128.0f, 1.0f / 128.0f);
    cmd->SetPipelineState(pso);
    cmd->Draw(3, 0);
    cmd->End();
    fixture_.gl->Finish();

    // Uniform input has zero luma edge -> early out -> passthrough.
    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_NEAR(px[0], 90, 2) << "R got " << (int)px[0];
    EXPECT_NEAR(px[1], 140, 2) << "G got " << (int)px[1];
    EXPECT_NEAR(px[2], 200, 2) << "B got " << (int)px[2];
}

TEST_F(GL46GraphicsTest, FxaaSmoothsLumaEdgeOnlyAtTheEdge) {
    // Real FXAA behaviour (9.275): a high-contrast vertical edge is
    // blended at the boundary while flat regions stay untouched.
    Rendering::PostProcessPipeline pipeline;
    ASSERT_TRUE(pipeline.Initialize(*fixture_.device));
    auto* pso = pipeline.GetPSO(Rendering::PostProcessEffect::FXAA);
    ASSERT_NE(pso, nullptr);

    uint8_t color[8 * 8 * 4];
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            const int i = y * 8 + x;
            const uint8_t value = x < 4 ? 0 : 255; // step edge at x=4
            color[i * 4 + 0] = value;
            color[i * 4 + 1] = value;
            color[i * 4 + 2] = value;
            color[i * 4 + 3] = 255;
        }
    }
    auto tex = MakeConstantTexture(*fixture_.device, Format::RGBA8_UNorm, color, 8, 8);
    ASSERT_NE(tex, nullptr);

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetShaderResource(0, 0, tex.get());
    cmd->SetGraphicsVec2("u_TexelSize", 1.0f / 128.0f, 1.0f / 128.0f);
    cmd->SetPipelineState(pso);
    cmd->Draw(3, 0);
    cmd->End();
    fixture_.gl->Finish();

    // Screen centre (64, 64) maps to uv ~0.504, just right of the
    // edge at uv 0.5 -> must be a blend, neither pure black nor white.
    const std::vector<uint8_t> edge = fixture_.ReadCenter();
    EXPECT_GT(edge[0], 10) << "edge pixel should be blended, R=" << (int)edge[0];
    EXPECT_LT(edge[0], 245) << "edge pixel should be blended, R=" << (int)edge[0];

    // Far from the edge the early-out must keep the exact source value.
    const std::vector<uint8_t> dark = fixture_.ReadPixel(8, 64);
    EXPECT_LT(dark[0], 9) << "far dark pixel untouched, R=" << (int)dark[0];
    const std::vector<uint8_t> bright = fixture_.ReadPixel(120, 64);
    EXPECT_GT(bright[0], 246) << "far bright pixel untouched, R=" << (int)bright[0];
}

TEST_F(GL46GraphicsTest, TaaResolveClampsHistoryToNeighborhood) {
    Rendering::PostProcessPipeline pipeline;
    ASSERT_TRUE(pipeline.Initialize(*fixture_.device));
    auto* pso = pipeline.GetPSO(Rendering::PostProcessEffect::TAA);
    ASSERT_NE(pso, nullptr) << "TAA slot must hold the real resolve PSO";

    // 2x2 current: left texels 0, right texels 255. With the 128-wide
    // viewport the centre fragment sits at uv 0.5039 -> bilinear
    // current value ~129.5; the +-1 texel neighbours clamp to exactly
    // 0 and 255, so the neighbourhood range is the full [0,255].
    const uint8_t current[2 * 2 * 4] = {
        0, 0, 0, 255,     255, 255, 255, 255,
        0, 0, 0, 255,     255, 255, 255, 255,
    };
    auto currentTex =
        MakeConstantTexture(*fixture_.device, Format::RGBA8_UNorm, current, 2, 2);
    ASSERT_NE(currentTex, nullptr);

    const auto draw = [&](uint8_t historyValue, float blend) {
        uint8_t history[2 * 2 * 4];
        for (int i = 0; i < 4; ++i) {
            history[i * 4 + 0] = historyValue;
            history[i * 4 + 1] = historyValue;
            history[i * 4 + 2] = historyValue;
            history[i * 4 + 3] = 255;
        }
        auto historyTex = MakeConstantTexture(*fixture_.device,
                                              Format::RGBA8_UNorm, history, 2, 2);
        fixture_.ClearBlack();
        auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
        EXPECT_NE(cmd, nullptr);
        cmd->Begin();
        cmd->BindNativeFramebuffer(fixture_.fbo);
        cmd->SetShaderResource(0, 0, currentTex.get());
        cmd->SetShaderResource(0, 1, historyTex.get());
        // One texel of the 2x2 source in uv units: the +-1 neighbours
        // then clamp to exactly 0 and 255 (the full range).
        cmd->SetGraphicsVec2("u_TexelSize", 0.5f, 0.5f);
        Rendering::ExecuteTAAResolve(*cmd, pso, blend);
        cmd->End();
        fixture_.gl->Finish();
        return fixture_.ReadCenter();
    };

    // History inside the range: plain blend (129.5 + 100) / 2 ~ 115.
    EXPECT_NEAR(draw(100, 0.5f)[0], 115, 2);
    // History above the range: clamped to 255 -> (129.5 + 255) / 2 ~ 192.
    EXPECT_NEAR(draw(255, 0.5f)[0], 192, 2);
    // Zero history weight: current frame only.
    EXPECT_NEAR(draw(255, 0.0f)[0], 129, 2);
}

TEST_F(GL46GraphicsTest, ProductionTaaShaderResolvesWithClamp) {
    // The production TAA twin (taa_resolve.frag paired with
    // object_id_highlight.vert) run through the raw-GL factory shader,
    // exactly like Application's post pass does (9.282).
    auto shader = fixture_.factory->CreateShader(
        "assets/shaders/object_id_highlight.vert",
        "assets/shaders/taa_resolve.frag");
    ASSERT_TRUE(shader != nullptr);
    ASSERT_FALSE(shader->IsFailed());
    ASSERT_TRUE(shader->IsLoaded());

    // 2x2 current (left 0, right 255): with the fullscreen vUv the centre
    // is exactly 0.5 in uv, so current = 127.5 and the +-1 texel ring
    // (u_TexelSize = 0.5) clamps to the exact [0,255] range.
    uint8_t current[2 * 2 * 4] = {
        0, 0, 0, 255,     255, 255, 255, 255,
        0, 0, 0, 255,     255, 255, 255, 255,
    };
    auto currentTex =
        MakeConstantTexture(*fixture_.device, Format::RGBA8_UNorm, current, 2, 2);
    ASSERT_NE(currentTex, nullptr);

    const auto draw = [&](uint8_t historyValue, float blend) {
        uint8_t history[2 * 2 * 4];
        for (int i = 0; i < 4; ++i) {
            history[i * 4 + 0] = historyValue;
            history[i * 4 + 1] = historyValue;
            history[i * 4 + 2] = historyValue;
            history[i * 4 + 3] = 255;
        }
        auto historyTex = MakeConstantTexture(*fixture_.device,
                                              Format::RGBA8_UNorm, history, 2, 2);
        EXPECT_NE(historyTex, nullptr);

        GLuint vao = 0;
        fixture_.gl->GenVertexArrays(1, &vao);
        fixture_.ClearBlack();
        fixture_.gl->Viewport(0, 0, kSize, kSize);
        shader->Bind();
        fixture_.gl->ActiveTexture(GL_TEXTURE0);
        fixture_.gl->BindTexture(GL_TEXTURE_2D,
                                 dynamic_cast<GL46Texture*>(currentTex.get())->GetGLHandle());
        shader->SetInt("u_Current", 0);
        fixture_.gl->ActiveTexture(GL_TEXTURE1);
        fixture_.gl->BindTexture(GL_TEXTURE_2D,
                                 dynamic_cast<GL46Texture*>(historyTex.get())->GetGLHandle());
        shader->SetInt("u_History", 1);
        const float texel[2] = {0.5f, 0.5f};
        shader->SetVec2("u_TexelSize", texel);
        shader->SetFloat("u_BlendFactor", blend);
        fixture_.gl->BindVertexArray(vao);
        fixture_.gl->DrawArrays(GL_TRIANGLES, 0, 3);
        fixture_.gl->BindVertexArray(0);
        shader->Unbind();
        fixture_.gl->ActiveTexture(GL_TEXTURE1);
        fixture_.gl->BindTexture(GL_TEXTURE_2D, 0);
        fixture_.gl->ActiveTexture(GL_TEXTURE0);
        fixture_.gl->BindTexture(GL_TEXTURE_2D, 0);
        fixture_.gl->DeleteVertexArrays(1, &vao);
        fixture_.gl->Finish();
        return fixture_.ReadCenter();
    };

    // History inside the range: (127.5 + 100) / 2 ~ 114.
    EXPECT_NEAR(draw(100, 0.5f)[0], 114, 2);
    // History above the range: clamped to 255 -> (127.5 + 255) / 2 ~ 191.
    EXPECT_NEAR(draw(255, 0.5f)[0], 191, 2);
    // Zero history weight: current frame only.
    EXPECT_NEAR(draw(255, 0.0f)[0], 128, 2);
}

TEST_F(GL46GraphicsTest, SpirvShaderBinaryLoadsAndDraws) {
    // 9.288: SPIR-V stages load through ARB_gl_spirv (glShaderBinary +
    // glSpecializeShader) instead of the former not-implemented stub.
    // Fixtures: tests/test_renderer/data/spirv_probe.* (compiled with
    // glslangValidator -G, OpenGL semantics).
    auto shader = fixture_.factory->CreateShaderFromStages({
        {ShaderStageType::Vertex, ShaderSourceType::SPIRV,
         "tests/test_renderer/data/spirv_probe.vert.spv"},
        {ShaderStageType::Fragment, ShaderSourceType::SPIRV,
         "tests/test_renderer/data/spirv_probe.frag.spv"},
    });
    ASSERT_TRUE(shader != nullptr);
    ASSERT_FALSE(shader->IsFailed()) << "SPIR-V stages must compile";
    ASSERT_TRUE(shader->IsLoaded());

    GLuint vao = 0;
    fixture_.gl->GenVertexArrays(1, &vao);
    fixture_.ClearBlack();
    fixture_.gl->Viewport(0, 0, kSize, kSize);
    shader->Bind();
    fixture_.gl->BindVertexArray(vao);
    fixture_.gl->DrawArrays(GL_TRIANGLES, 0, 3);
    fixture_.gl->BindVertexArray(0);
    shader->Unbind();
    fixture_.gl->DeleteVertexArrays(1, &vao);
    fixture_.gl->Finish();

    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_LT(px[0], 8) << "R=" << (int)px[0];
    EXPECT_GT(px[1], 250) << "G=" << (int)px[1];
    EXPECT_LT(px[2], 8) << "B=" << (int)px[2];

    // Garbage modules must fail cleanly (no crash, shader not usable).
    auto bad = fixture_.factory->CreateShaderFromStages({
        {ShaderStageType::Vertex, ShaderSourceType::SPIRV, std::string(64, '\x01')},
        {ShaderStageType::Fragment, ShaderSourceType::SPIRV, std::string(64, '\x01')},
    });
    EXPECT_TRUE(bad == nullptr || bad->IsFailed() || !bad->IsLoaded())
        << "garbage SPIR-V must not report a usable shader";
}

TEST_F(GL46GraphicsTest, ProductionTaaReprojectsHistoryWithDepth) {
    // 9.296: history is sampled at the reprojected uv (depth -> world ->
    // previous view-projection), with an on-screen check falling back to
    // the current uv.
    auto shader = fixture_.factory->CreateShader(
        "assets/shaders/object_id_highlight.vert",
        "assets/shaders/taa_resolve.frag");
    ASSERT_TRUE(shader != nullptr);
    ASSERT_FALSE(shader->IsFailed());
    ASSERT_TRUE(shader->IsLoaded());

    // current 2x2: left 0 / right 255; history 2x2: left 50 / right 200.
    uint8_t current[2 * 2 * 4] = {
        0, 0, 0, 255,     255, 255, 255, 255,
        0, 0, 0, 255,     255, 255, 255, 255,
    };
    uint8_t history[2 * 2 * 4];
    for (int i = 0; i < 4; ++i) {
        history[i * 4 + 0] = history[i * 4 + 1] = history[i * 4 + 2] =
            (i % 2 == 0) ? 50 : 200;
        history[i * 4 + 3] = 255;
    }
    std::vector<float> depth(4, 0.5f);
    auto currentTex =
        MakeConstantTexture(*fixture_.device, Format::RGBA8_UNorm, current, 2, 2);
    auto historyTex =
        MakeConstantTexture(*fixture_.device, Format::RGBA8_UNorm, history, 2, 2);
    auto depthTex = MakeConstantTexture(
        *fixture_.device, Format::D32_Float,
        reinterpret_cast<const uint8_t*>(depth.data()), 2, 2);
    ASSERT_NE(depthTex, nullptr);

    const auto draw = [&](int useReprojection, float shiftNdcX) {
        Engine::Mat4 prevVp;
        prevVp.data[12] = shiftNdcX; // clip.x += shift * w
        GLuint vao = 0;
        fixture_.gl->GenVertexArrays(1, &vao);
        fixture_.ClearBlack();
        fixture_.gl->Viewport(0, 0, kSize, kSize);
        shader->Bind();
        fixture_.gl->ActiveTexture(GL_TEXTURE0);
        fixture_.gl->BindTexture(
            GL_TEXTURE_2D,
            dynamic_cast<GL46Texture*>(currentTex.get())->GetGLHandle());
        shader->SetInt("u_Current", 0);
        fixture_.gl->ActiveTexture(GL_TEXTURE1);
        fixture_.gl->BindTexture(
            GL_TEXTURE_2D,
            dynamic_cast<GL46Texture*>(historyTex.get())->GetGLHandle());
        shader->SetInt("u_History", 1);
        fixture_.gl->ActiveTexture(GL_TEXTURE2);
        fixture_.gl->BindTexture(
            GL_TEXTURE_2D,
            dynamic_cast<GL46Texture*>(depthTex.get())->GetGLHandle());
        shader->SetInt("u_Depth", 2);
        shader->SetInt("u_UseReprojection", useReprojection);
        Engine::Mat4 identity;
        shader->SetMat4("u_InvViewProj", identity.Data());
        shader->SetMat4("u_PrevViewProj", prevVp.Data());
        const float texel[2] = {0.5f, 0.5f};
        shader->SetVec2("u_TexelSize", texel);
        shader->SetFloat("u_BlendFactor", 0.5f);
        fixture_.gl->BindVertexArray(vao);
        fixture_.gl->DrawArrays(GL_TRIANGLES, 0, 3);
        fixture_.gl->BindVertexArray(0);
        shader->Unbind();
        for (int unit = 2; unit >= 0; --unit) {
            fixture_.gl->ActiveTexture(GL_TEXTURE0 + unit);
            fixture_.gl->BindTexture(GL_TEXTURE_2D, 0);
        }
        fixture_.gl->DeleteVertexArrays(1, &vao);
        fixture_.gl->Finish();
        return fixture_.ReadCenter();
    };

    // No reprojection: history at vUv ~0.504 -> ~126 -> (129.5 + 126)/2 ~ 128.
    EXPECT_NEAR(draw(0, 0.0f)[0], 128, 2);
    // +0.25 NDC shifts the history uv by +0.125 (history sample ~164); the
    // YCoCg variance clip (9.310) bounds it to the neighbourhood, measured
    // deterministic result 138.
    EXPECT_NEAR(draw(1, 0.25f)[0], 138, 3);
    // Off-screen reprojection falls back to the current uv.
    EXPECT_NEAR(draw(1, 10.0f)[0], 128, 2);
}

TEST_F(GL46GraphicsTest, ProductionBloomExtractAndComposite) {
    // 9.298: the production bloom shaders (paired with
    // post_fullscreen.vert) driven like Application does: std140 params
    // in a UBO bound at point 0.
    auto extract = fixture_.factory->CreateShader(
        "assets/shaders/post_fullscreen.vert",
        "assets/shaders/post_bloom_extract.frag");
    auto composite = fixture_.factory->CreateShader(
        "assets/shaders/post_fullscreen.vert",
        "assets/shaders/post_bloom_composite.frag");
    ASSERT_TRUE(extract != nullptr);
    ASSERT_FALSE(extract->IsFailed());
    ASSERT_TRUE(composite != nullptr);
    ASSERT_FALSE(composite->IsFailed());

    RHIBufferDesc uboDesc;
    uboDesc.size = sizeof(Rendering::PostProcessUBO);
    uboDesc.memoryUsage = MemoryUsage::CPU_To_GPU;
    auto ubo = fixture_.device->CreateBuffer(uboDesc);
    ASSERT_NE(ubo, nullptr);
    auto* uboMapped = static_cast<Rendering::PostProcessUBO*>(ubo->GetMappedPtr());
    ASSERT_NE(uboMapped, nullptr);
    *uboMapped = Rendering::PostProcessUBO{};
    uboMapped->bloomThreshold = 0.5f;
    uboMapped->bloomIntensity = 1.0f;
    const GLuint uboHandle = dynamic_cast<GL46Buffer*>(ubo.get())->GetGLHandle();
    ASSERT_NE(uboHandle, 0u);

    uint8_t scene[2 * 2 * 4];
    uint8_t bloom[2 * 2 * 4];
    for (int i = 0; i < 4; ++i) {
        scene[i * 4 + 0] = scene[i * 4 + 1] = scene[i * 4 + 2] = 200;
        scene[i * 4 + 3] = 255;
        bloom[i * 4 + 0] = bloom[i * 4 + 1] = bloom[i * 4 + 2] = 20;
        bloom[i * 4 + 3] = 255;
    }
    auto sceneTex =
        MakeConstantTexture(*fixture_.device, Format::RGBA8_UNorm, scene, 2, 2);
    auto bloomTex =
        MakeConstantTexture(*fixture_.device, Format::RGBA8_UNorm, bloom, 2, 2);

    GLuint vao = 0;
    fixture_.gl->GenVertexArrays(1, &vao);
    const auto run = [&](Shader* shader, GLuint tex0, const char* name0,
                         GLuint tex1, const char* name1) {
        fixture_.ClearBlack();
        fixture_.gl->Viewport(0, 0, kSize, kSize);
        fixture_.gl->BindBufferBase(GL_UNIFORM_BUFFER, 0, uboHandle);
        shader->Bind();
        fixture_.gl->ActiveTexture(GL_TEXTURE0);
        fixture_.gl->BindTexture(GL_TEXTURE_2D, tex0);
        shader->SetInt(name0, 0);
        if (tex1) {
            fixture_.gl->ActiveTexture(GL_TEXTURE1);
            fixture_.gl->BindTexture(GL_TEXTURE_2D, tex1);
            shader->SetInt(name1, 1);
        }
        fixture_.gl->BindVertexArray(vao);
        fixture_.gl->DrawArrays(GL_TRIANGLES, 0, 3);
        fixture_.gl->BindVertexArray(0);
        shader->Unbind();
        fixture_.gl->ActiveTexture(GL_TEXTURE1);
        fixture_.gl->BindTexture(GL_TEXTURE_2D, 0);
        fixture_.gl->ActiveTexture(GL_TEXTURE0);
        fixture_.gl->BindTexture(GL_TEXTURE_2D, 0);
        fixture_.gl->Finish();
        return fixture_.ReadCenter();
    };

    // Extract: lum(200/255)=0.784 -> amount=0.284 -> 200*0.284 ~ 57.
    const auto extracted = run(
        extract.get(),
        dynamic_cast<GL46Texture*>(sceneTex.get())->GetGLHandle(),
        "u_SceneColor", 0, nullptr);
    const double lum = 200.0 / 255.0;
    const int wantExtract =
        static_cast<int>((200.0 / 255.0) * std::min(1.0, lum - 0.5) * 255.0 + 0.5);
    EXPECT_NEAR(extracted[0], wantExtract, 3) << "extract R=" << (int)extracted[0];

    // Composite: scene + bloom * intensity = 200 + 20 = 220 (no clamp).
    const auto composited = run(
        composite.get(),
        dynamic_cast<GL46Texture*>(sceneTex.get())->GetGLHandle(),
        "u_SceneColor",
        dynamic_cast<GL46Texture*>(bloomTex.get())->GetGLHandle(), "u_Bloom");
    EXPECT_NEAR(composited[0], 220, 3) << "composite R=" << (int)composited[0];
    EXPECT_NEAR(composited[1], 220, 3);
    EXPECT_NEAR(composited[2], 220, 3);

    fixture_.gl->DeleteVertexArrays(1, &vao);
}

TEST_F(GL46GraphicsTest, VelocityPassWritesScreenSpaceMotion) {
    // 9.310: the real velocity pass (MeshRenderer + production shaders):
    // zero on first sight, real motion afterwards, zero after a hidden
    // frame, zero for a newly added entity.
    auto shader = fixture_.factory->CreateShader(
        "assets/shaders/velocity.vert", "assets/shaders/velocity.frag");
    ASSERT_TRUE(shader != nullptr);
    ASSERT_FALSE(shader->IsFailed());
    ASSERT_TRUE(shader->IsLoaded());

    Engine::MeshRenderer renderer(*fixture_.factory, *fixture_.context);

    auto mesh = std::make_shared<Engine::Mesh>();
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(-0.5f, -0.5f, 0.0f);
    vertices[1].position = Engine::Vec3(0.5f, -0.5f, 0.0f);
    vertices[2].position = Engine::Vec3(0.5f, 0.5f, 0.0f);
    vertices[3].position = Engine::Vec3(-0.5f, 0.5f, 0.0f);
    mesh->SetVertices(vertices);
    mesh->SetIndices({0, 1, 2, 0, 2, 3});

    auto object = std::make_shared<Engine::GameObject>("Mover");
    auto* meshComp = object->AddComponent<Engine::MeshComponent>();
    ASSERT_NE(meshComp, nullptr);
    meshComp->SetMesh(mesh);
    std::vector<Engine::GameObject*> objects = {object.get()};

    GLuint targetTex = 0;
    GLuint targetFbo = 0;
    fixture_.gl->GenTextures(1, &targetTex);
    fixture_.gl->BindTexture(GL_TEXTURE_2D, targetTex);
    fixture_.gl->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, 8, 8, 0, GL_RGBA,
                           GL_FLOAT, nullptr);
    fixture_.gl->GenFramebuffers(1, &targetFbo);
    fixture_.gl->BindFramebuffer(GL_FRAMEBUFFER, targetFbo);
    fixture_.gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                     GL_TEXTURE_2D, targetTex, 0);
    ASSERT_EQ(fixture_.gl->CheckFramebufferStatus(GL_FRAMEBUFFER),
              GL_FRAMEBUFFER_COMPLETE);

    const Engine::Mat4 identity;
    const auto runFrame = [&]() {
        fixture_.gl->BindFramebuffer(GL_FRAMEBUFFER, targetFbo);
        fixture_.gl->Viewport(0, 0, 8, 8);
        fixture_.gl->ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        fixture_.gl->Clear(GL_COLOR_BUFFER_BIT);
        renderer.RenderVelocity(objects, shader, identity, identity);
        fixture_.gl->Finish();
        float px[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        fixture_.gl->ReadBuffer(GL_COLOR_ATTACHMENT0);
        fixture_.gl->ReadPixels(4, 4, 1, 1, GL_RGBA, GL_FLOAT, px);
        return std::array<float, 2>{px[0], px[1]};
    };

    // First sight: prev = curr -> zero velocity.
    auto v = runFrame();
    EXPECT_NEAR(v[0], 0.0f, 1e-5f);
    EXPECT_NEAR(v[1], 0.0f, 1e-5f);

    // Moved +0.2 world X (identity VP): uv shifts by +0.1.
    object->GetTransform().SetPosition(0.2f, 0.0f, 0.0f);
    v = runFrame();
    EXPECT_NEAR(v[0], 0.1f, 1e-4f);
    EXPECT_NEAR(v[1], 0.0f, 1e-4f);

    // No movement: velocity is zero again.
    v = runFrame();
    EXPECT_NEAR(v[0], 0.0f, 1e-5f);

    // Hidden for one frame, then visible: the gap resets history.
    meshComp->m_Visible = false;
    (void)runFrame();
    meshComp->m_Visible = true;
    object->GetTransform().SetPosition(0.5f, 0.0f, 0.0f);
    v = runFrame();
    EXPECT_NEAR(v[0], 0.0f, 1e-5f) << "hidden -> visible starts at zero";

    // A newly added entity also starts at zero.
    auto late = std::make_shared<Engine::GameObject>("Late");
    auto* lateComp = late->AddComponent<Engine::MeshComponent>();
    lateComp->SetMesh(mesh);
    objects.push_back(late.get());
    v = runFrame();
    EXPECT_NEAR(v[0], 0.0f, 1e-5f) << "the mover did not move";
    // The centre pixel may be the late object; its first frame is zero too.
    late->GetTransform().SetPosition(0.1f, 0.0f, 0.0f);
    v = runFrame();
    EXPECT_GT(std::abs(v[0]) + std::abs(v[1]), 0.0f)
        << "second frame of the late entity has real motion";

    fixture_.gl->DeleteFramebuffers(1, &targetFbo);
    fixture_.gl->DeleteTextures(1, &targetTex);
}

TEST_F(GL46GraphicsTest, ProductionTaaUsesVelocityTexture) {
    // 9.310: u_UseVelocity drives the history uv from the velocity pass
    // output; an off-screen reprojected uv is rejected back to the
    // current pixel.
    auto shader = fixture_.factory->CreateShader(
        "assets/shaders/object_id_highlight.vert",
        "assets/shaders/taa_resolve.frag");
    ASSERT_TRUE(shader != nullptr);
    ASSERT_FALSE(shader->IsFailed());

    uint8_t current[2 * 2 * 4] = {
        0, 0, 0, 255,     255, 255, 255, 255,
        0, 0, 0, 255,     255, 255, 255, 255,
    };
    uint8_t history[2 * 2 * 4];
    for (int i = 0; i < 4; ++i) {
        history[i * 4 + 0] = history[i * 4 + 1] = history[i * 4 + 2] =
            (i % 2 == 0) ? 50 : 200;
        history[i * 4 + 3] = 255;
    }
    std::vector<float> depth(4, 0.5f);
    auto currentTex =
        MakeConstantTexture(*fixture_.device, Format::RGBA8_UNorm, current, 2, 2);
    auto historyTex =
        MakeConstantTexture(*fixture_.device, Format::RGBA8_UNorm, history, 2, 2);
    auto depthTex = MakeConstantTexture(
        *fixture_.device, Format::D32_Float,
        reinterpret_cast<const uint8_t*>(depth.data()), 2, 2);

    const auto draw = [&](float velX) {
        float velocityData[2 * 2 * 2];
        for (int i = 0; i < 4; ++i) {
            velocityData[i * 2 + 0] = velX;
            velocityData[i * 2 + 1] = 0.0f;
        }
        auto velocityTex = MakeConstantTexture(
            *fixture_.device, Format::RG32_Float,
            reinterpret_cast<const uint8_t*>(velocityData), 2, 2);
        GLuint vao = 0;
        fixture_.gl->GenVertexArrays(1, &vao);
        fixture_.ClearBlack();
        fixture_.gl->Viewport(0, 0, kSize, kSize);
        shader->Bind();
        const GLuint textures[4] = {
            dynamic_cast<GL46Texture*>(currentTex.get())->GetGLHandle(),
            dynamic_cast<GL46Texture*>(historyTex.get())->GetGLHandle(),
            dynamic_cast<GL46Texture*>(depthTex.get())->GetGLHandle(),
            dynamic_cast<GL46Texture*>(velocityTex.get())->GetGLHandle()};
        const char* names[4] = {"u_Current", "u_History", "u_Depth", "u_Velocity"};
        for (int unit = 0; unit < 4; ++unit) {
            fixture_.gl->ActiveTexture(GL_TEXTURE0 + unit);
            fixture_.gl->BindTexture(GL_TEXTURE_2D, textures[unit]);
            shader->SetInt(names[unit], unit);
        }
        shader->SetInt("u_UseVelocity", 1);
        shader->SetInt("u_UseReprojection", 0);
        const float texel[2] = {0.5f, 0.5f};
        shader->SetVec2("u_TexelSize", texel);
        shader->SetFloat("u_BlendFactor", 0.5f);
        fixture_.gl->BindVertexArray(vao);
        fixture_.gl->DrawArrays(GL_TRIANGLES, 0, 3);
        fixture_.gl->BindVertexArray(0);
        shader->Unbind();
        for (int unit = 3; unit >= 0; --unit) {
            fixture_.gl->ActiveTexture(GL_TEXTURE0 + unit);
            fixture_.gl->BindTexture(GL_TEXTURE_2D, 0);
        }
        fixture_.gl->DeleteVertexArrays(1, &vao);
        fixture_.gl->Finish();
        return fixture_.ReadCenter();
    };

    const auto noVelocity = draw(0.0f);
    const auto shifted = draw(0.125f);
    EXPECT_NE(shifted[0], noVelocity[0])
        << "velocity must move the history sample";

    // Huge velocity -> history uv is off-screen -> rejected to the current
    // uv. The weight boost also halves the history weight, so allow a
    // small tolerance rather than byte equality.
    const auto rejected = draw(5.0f);
    EXPECT_NEAR(rejected[0], noVelocity[0], 3)
        << "off-screen history is rejected";
}

TEST_F(GL46GraphicsTest, InstancedIndexedDrawRendersBothInstances) {
    // 9.314: DrawIndexedInstanced reaches glDrawElementsInstancedBaseVertexBaseInstance;
    // each instance covers its own half (gl_InstanceID in the shaders).
    GraphicsPSODesc desc = GraphicsPSODesc::DefaultUI();
    desc.vertexShader = SID("gl46_inst_vs");
    desc.pixelShader = SID("gl46_inst_ps");
    desc.depthStencil.depthTest = false;
    desc.depthStencil.depthWrite = false;
    desc.rasterizer.cullMode = CullMode::None;
    auto pso = fixture_.device->CreateGraphicsPSO(desc);
    ASSERT_NE(dynamic_cast<GL46PipelineState*>(pso.get())->program, 0u);

    const uint32_t indices[3] = {0, 1, 2};
    RHIBufferDesc ibd;
    ibd.size = sizeof(indices);
    ibd.memoryUsage = MemoryUsage::CPU_To_GPU;
    ibd.initialData = indices;
    auto ib = fixture_.device->CreateBuffer(ibd);
    ASSERT_NE(ib, nullptr);

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetPipelineState(pso.get());
    cmd->SetIndexBuffer(ib.get(), 0);
    cmd->DrawIndexedInstanced(3, 2, 0, 0, 0);
    cmd->End();
    fixture_.gl->Finish();

    const auto left = fixture_.ReadPixel(16, 16);
    EXPECT_GT(left[0], 240) << "instance 0 is red, R=" << (int)left[0];
    EXPECT_LT(left[1], 16) << "G=" << (int)left[1];
    const auto right = fixture_.ReadPixel(112, 16);
    EXPECT_GT(right[1], 240) << "instance 1 is green, G=" << (int)right[1];
    EXPECT_LT(right[0], 16) << "R=" << (int)right[0];
}

TEST_F(GL46GraphicsTest, MeshRendererInstancesShareOneDrawCall) {
    // 9.317: MeshRenderer collapses consecutive static objects that share a
    // mesh + material into a single instanced draw. Two translated quads
    // cover the left/right halves of the target.
    auto shader = fixture_.factory->CreateShaderFromStages({
        {ShaderStageType::Vertex, ShaderSourceType::GLSL, std::string(R"(
#version 460 core
layout(location = 0) in vec3 aPos;
uniform mat4 u_Model;
uniform mat4 u_View;
uniform mat4 u_Projection;
uniform mat4 u_MVP;
uniform int u_Instanced = 0;
layout(std430, binding = 6) readonly buffer InstanceModels { mat4 u_Models[]; };
void main() {
    mat4 model = (u_Instanced != 0) ? u_Models[gl_InstanceID] : u_Model;
    gl_Position = (u_Instanced != 0)
        ? u_Projection * u_View * model * vec4(aPos, 1.0)
        : u_MVP * vec4(aPos, 1.0);
}
)")},
        {ShaderStageType::Fragment, ShaderSourceType::GLSL, std::string(R"(
#version 460 core
uniform vec4 u_ObjectColor;
out vec4 o_Color;
void main() { o_Color = u_ObjectColor; }
)")},
    });
    ASSERT_TRUE(shader != nullptr);
    ASSERT_FALSE(shader->IsFailed());
    ASSERT_TRUE(shader->IsLoaded());

    Engine::MeshRenderer renderer(*fixture_.factory, *fixture_.context);
    renderer.SetShader(shader);
    renderer.SetCameraMatrices(Engine::Mat4{}, Engine::Mat4{},
                               Engine::Vec3(0.0f, 0.0f, 5.0f));

    auto mesh = std::make_shared<Engine::Mesh>();
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(-0.5f, -0.5f, 0.0f);
    vertices[1].position = Engine::Vec3(0.5f, -0.5f, 0.0f);
    vertices[2].position = Engine::Vec3(0.5f, 0.5f, 0.0f);
    vertices[3].position = Engine::Vec3(-0.5f, 0.5f, 0.0f);
    mesh->SetVertices(vertices);
    mesh->SetIndices({0, 1, 2, 0, 2, 3});

    auto makeObject = [&](const char* name, float x) {
        auto object = std::make_shared<Engine::GameObject>(name);
        auto* mc = object->AddComponent<Engine::MeshComponent>();
        mc->SetMesh(mesh);
        object->GetTransform().SetPosition(x, 0.0f, 0.0f);
        return object;
    };
    auto left = makeObject("Left", -0.5f);
    auto right = makeObject("Right", 0.5f);
    std::vector<Engine::GameObject*> objects = {left.get(), right.get()};
    auto* leftComp = left->GetComponent<Engine::MeshComponent>();
    auto* rightComp = right->GetComponent<Engine::MeshComponent>();
    ASSERT_NE(leftComp, nullptr);
    ASSERT_NE(rightComp, nullptr);

    fixture_.ClearBlack();
    fixture_.gl->Viewport(0, 0, kSize, kSize);
    (void)fixture_.context->GetAndResetDrawCallCount();
    renderer.Render(objects);
    fixture_.gl->Finish();

    EXPECT_EQ(fixture_.context->GetAndResetDrawCallCount(), 1u)
        << "both instances must collapse into one instanced draw";
    EXPECT_EQ(renderer.GetLastInstancedBatchCount(), 1u);
    EXPECT_EQ(renderer.GetLastInstancedInstanceCount(), 2u);
    const auto leftPx = fixture_.ReadPixel(32, 64);
    const auto rightPx = fixture_.ReadPixel(96, 64);
    EXPECT_GT(leftPx[0], 240) << "left instance missing";
    EXPECT_GT(rightPx[0], 240) << "right instance missing";

    // Different material state breaks the batch: two ordinary draws.
    rightComp->m_Color = Engine::Vec4(1.0f, 0.0f, 0.0f, 1.0f);
    fixture_.ClearBlack();
    fixture_.gl->Viewport(0, 0, kSize, kSize);
    (void)fixture_.context->GetAndResetDrawCallCount();
    renderer.Render(objects);
    fixture_.gl->Finish();
    EXPECT_EQ(fixture_.context->GetAndResetDrawCallCount(), 2u);
    EXPECT_EQ(renderer.GetLastInstancedBatchCount(), 0u);
    const auto tinted = fixture_.ReadPixel(96, 64);
    EXPECT_GT(tinted[0], 200) << "right half should be red";
    EXPECT_LT(tinted[1], 32) << "right half should be red";
}

TEST_F(GL46GraphicsTest, MeshRendererSelectsLodByCameraDistance) {
    // 9.318: Mesh LOD chain selection + MeshRenderer consumption. LOD0 is a
    // fullscreen quad; LOD1 is a tiny corner quad that leaves the center
    // untouched, so the center pixel proves which mesh was drawn.
    auto shader = fixture_.factory->CreateShaderFromStages({
        {ShaderStageType::Vertex, ShaderSourceType::GLSL, std::string(R"(
#version 460 core
layout(location = 0) in vec3 aPos;
uniform mat4 u_Model;
uniform mat4 u_View;
uniform mat4 u_Projection;
uniform mat4 u_MVP;
uniform int u_Instanced = 0;
layout(std430, binding = 6) readonly buffer InstanceModels { mat4 u_Models[]; };
void main() {
    mat4 model = (u_Instanced != 0) ? u_Models[gl_InstanceID] : u_Model;
    gl_Position = (u_Instanced != 0)
        ? u_Projection * u_View * model * vec4(aPos, 1.0)
        : u_MVP * vec4(aPos, 1.0);
}
)")},
        {ShaderStageType::Fragment, ShaderSourceType::GLSL, std::string(R"(
#version 460 core
uniform vec4 u_ObjectColor;
out vec4 o_Color;
void main() { o_Color = u_ObjectColor; }
)")},
    });
    ASSERT_TRUE(shader != nullptr);
    ASSERT_FALSE(shader->IsFailed());
    ASSERT_TRUE(shader->IsLoaded());

    auto makeQuad = [](float x0, float y0, float x1, float y1) {
        auto mesh = std::make_shared<Engine::Mesh>();
        std::vector<Engine::Vertex3D> vertices(4);
        vertices[0].position = Engine::Vec3(x0, y0, 0.0f);
        vertices[1].position = Engine::Vec3(x1, y0, 0.0f);
        vertices[2].position = Engine::Vec3(x1, y1, 0.0f);
        vertices[3].position = Engine::Vec3(x0, y1, 0.0f);
        mesh->SetVertices(vertices);
        mesh->SetIndices({0, 1, 2, 0, 2, 3});
        return mesh;
    };
    auto lod0 = makeQuad(-1.0f, -1.0f, 1.0f, 1.0f);
    auto lod1 = makeQuad(-1.0f, -1.0f, -0.8f, -0.8f);

    // Pure selection contract: thresholds, bias, invalid entries rejected.
    lod0->AddLODLevel(nullptr, 2.0f);
    lod0->AddLODLevel(lod0, 3.0f);
    lod0->AddLODLevel(lod1, -5.0f);
    lod0->AddLODLevel(lod1, std::numeric_limits<float>::quiet_NaN());
    EXPECT_EQ(lod0->GetLODCount(), 1u);
    lod0->AddLODLevel(lod1, 10.0f);
    ASSERT_EQ(lod0->GetLODCount(), 2u);
    EXPECT_EQ(lod0->SelectLODIndex(9.99f), 0u);
    EXPECT_EQ(lod0->SelectLODIndex(10.0f), 1u);
    EXPECT_EQ(lod0->SelectLODIndex(15.0f, 2.0f), 0u);
    EXPECT_EQ(lod0->SelectLODIndex(20.0f, 2.0f), 1u);

    Engine::MeshRenderer renderer(*fixture_.factory, *fixture_.context);
    renderer.SetShader(shader);
    auto object = std::make_shared<Engine::GameObject>("LodObject");
    auto* mc = object->AddComponent<Engine::MeshComponent>();
    mc->SetMesh(lod0);
    std::vector<Engine::GameObject*> objects = {object.get()};

    // Near camera (distance 5 < 10): LOD0 covers the center.
    renderer.SetCameraMatrices(Engine::Mat4{}, Engine::Mat4{},
                               Engine::Vec3(0.0f, 0.0f, 5.0f));
    fixture_.ClearBlack();
    fixture_.gl->Viewport(0, 0, kSize, kSize);
    renderer.Render(objects);
    fixture_.gl->Finish();
    EXPECT_GT(fixture_.ReadPixel(64, 64)[0], 220) << "LOD0 should cover center";
    EXPECT_EQ(renderer.GetLastLODCount(0), 1u);
    EXPECT_EQ(renderer.GetLastLODCount(1), 0u);

    // Far camera (distance 15 >= 10): LOD1 is selected, center goes black,
    // bottom-left corner is drawn.
    renderer.SetCameraMatrices(Engine::Mat4{}, Engine::Mat4{},
                               Engine::Vec3(0.0f, 0.0f, 15.0f));
    fixture_.ClearBlack();
    fixture_.gl->Viewport(0, 0, kSize, kSize);
    renderer.Render(objects);
    fixture_.gl->Finish();
    EXPECT_LT(fixture_.ReadPixel(64, 64)[0], 8) << "LOD1 should leave center empty";
    EXPECT_GT(fixture_.ReadPixel(4, 4)[0], 220) << "LOD1 corner should be drawn";
    EXPECT_EQ(renderer.GetLastLODCount(0), 0u);
    EXPECT_EQ(renderer.GetLastLODCount(1), 1u);

    // Bias 3 keeps LOD0 at distance 15 (threshold 10*3=30).
    renderer.SetLODBias(3.0f);
    fixture_.ClearBlack();
    renderer.Render(objects);
    fixture_.gl->Finish();
    EXPECT_GT(fixture_.ReadPixel(64, 64)[0], 220) << "bias should keep LOD0";
    EXPECT_EQ(renderer.GetLastLODCount(0), 1u);
    renderer.SetLODBias(1.0f);

    // Disabling LOD also renders LOD0.
    renderer.SetLODEnabled(false);
    fixture_.ClearBlack();
    renderer.Render(objects);
    fixture_.gl->Finish();
    EXPECT_GT(fixture_.ReadPixel(64, 64)[0], 220);
    EXPECT_EQ(renderer.GetLastLODCount(0), 1u);
}

TEST_F(GL46GraphicsTest, ShadowPassInstancesStaticCasters) {
    // 9.329: RenderShadowPass collapses consecutive static casters that
    // share mesh + material into one instanced depth draw per cascade.
    auto litShader = fixture_.factory->CreateShader(
        "assets/shaders/3d_lit.vert", "assets/shaders/3d_lit.frag");
    auto depthShader = fixture_.factory->CreateShader(
        "assets/shaders/depth_only.vert", "assets/shaders/depth_only.frag");
    ASSERT_TRUE(litShader && litShader->GetNativeHandle() != 0);
    ASSERT_TRUE(depthShader && depthShader->GetNativeHandle() != 0);

    Engine::MeshRenderer renderer(*fixture_.factory, *fixture_.context);
    renderer.SetShader(litShader);
    renderer.SetDepthShader(depthShader);
    Engine::PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0.0f, 0.0f, 5.0f});
    camera.LookAt({0.0f, 0.0f, 0.0f});
    renderer.SetCamera(&camera);

    Engine::Rendering::GLShadowMapper mapper(*fixture_.gl);
    Engine::Rendering::ShadowMapperConfig config;
    config.shadowMapSize = 256;
    config.numCascades = 1;
    config.sceneRadius = 10.0f;
    config.lightDir = Engine::Vec3::Normalize(Engine::Vec3(1.0f, 4.0f, 3.0f));
    config.lightPos = {2.0f, 8.0f, 6.0f};
    ASSERT_TRUE(mapper.InitializeGL(config));
    ASSERT_TRUE(mapper.IsValid());
    mapper.UpdateForFrame(camera.GetViewMatrix(), camera.GetProjectionMatrix(),
                          camera.GetPosition(), camera.GetNear(),
                          camera.GetFar());
    renderer.SetShadowMapper(&mapper);

    auto mesh = std::make_shared<Engine::Mesh>(Engine::Mesh::CreateCube(1.0f));
    auto makeCaster = [&](const char* name, float x) {
        auto obj = std::make_shared<Engine::GameObject>(name);
        auto* mc = obj->AddComponent<Engine::MeshComponent>();
        mc->SetMesh(mesh);
        obj->GetTransform().SetPosition(x, 0.0f, 0.0f);
        return obj;
    };
    auto left = makeCaster("Left", -0.8f);
    auto right = makeCaster("Right", 0.8f);
    std::vector<Engine::GameObject*> casters = {left.get(), right.get()};

    fixture_.gl->BindFramebuffer(GL_FRAMEBUFFER, mapper.GetFbo());
    fixture_.gl->Viewport(0, 0, 256, 256);
    (void)fixture_.context->GetAndResetDrawCallCount();
    renderer.RenderShadowPass(casters);
    fixture_.gl->Finish();
    EXPECT_EQ(fixture_.context->GetAndResetDrawCallCount(), 1u)
        << "both static casters must share one instanced shadow draw";
    EXPECT_EQ(renderer.GetLastInstancedBatchCount(), 1u);
    EXPECT_EQ(renderer.GetLastInstancedInstanceCount(), 2u);

    renderer.SetInstancingEnabled(false);
    fixture_.gl->BindFramebuffer(GL_FRAMEBUFFER, mapper.GetFbo());
    (void)fixture_.context->GetAndResetDrawCallCount();
    renderer.RenderShadowPass(casters);
    fixture_.gl->Finish();
    EXPECT_EQ(fixture_.context->GetAndResetDrawCallCount(), 2u);
    EXPECT_EQ(renderer.GetLastInstancedBatchCount(), 0u);
    fixture_.gl->BindFramebuffer(GL_FRAMEBUFFER, fixture_.fbo);
}

TEST_F(GL46GraphicsTest, DepthPrePassInstancesStaticMeshes) {
    // 9.329: the depth prepass batches consecutive static meshes. Pass 1
    // collapses both cubes into one instanced draw; the colour pass stays
    // per-object, so total draws are 3 instead of 4. Pixels prove both
    // halves reach the EQUAL-depth colour pass.
    auto litShader = fixture_.factory->CreateShader(
        "assets/shaders/3d_lit.vert", "assets/shaders/3d_lit.frag");
    auto depthShader = fixture_.factory->CreateShader(
        "assets/shaders/depth_only.vert", "assets/shaders/depth_only.frag");
    ASSERT_TRUE(litShader && litShader->GetNativeHandle() != 0);
    ASSERT_TRUE(depthShader && depthShader->GetNativeHandle() != 0);

    GLuint colorTex = 0;
    fixture_.gl->GenTextures(1, &colorTex);
    fixture_.gl->BindTexture(GL_TEXTURE_2D, colorTex);
    fixture_.gl->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kSize, kSize, 0,
                            GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    GLuint fbo = 0;
    fixture_.gl->GenFramebuffers(1, &fbo);
    fixture_.gl->BindFramebuffer(GL_FRAMEBUFFER, fbo);
    fixture_.gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                      GL_TEXTURE_2D, colorTex, 0);
    GLuint depthRb = 0;
    fixture_.gl->GenRenderbuffers(1, &depthRb);
    fixture_.gl->BindRenderbuffer(GL_RENDERBUFFER, depthRb);
    fixture_.gl->RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24,
                                     kSize, kSize);
    fixture_.gl->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                                         GL_RENDERBUFFER, depthRb);
    ASSERT_EQ(fixture_.gl->CheckFramebufferStatus(GL_FRAMEBUFFER),
              static_cast<GLenum>(GL_FRAMEBUFFER_COMPLETE));

    Engine::MeshRenderer renderer(*fixture_.factory, *fixture_.context);
    renderer.SetShader(litShader);
    renderer.SetDepthShader(depthShader);
    renderer.SetDepthPrePassEnabled(true);
    Engine::PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0.0f, 0.0f, 5.0f});
    camera.LookAt({0.0f, 0.0f, 0.0f});
    renderer.SetCamera(&camera);

    auto mesh = std::make_shared<Engine::Mesh>(Engine::Mesh::CreateCube(1.0f));
    auto makeBox = [&](const char* name, float x) {
        auto obj = std::make_shared<Engine::GameObject>(name);
        auto* mc = obj->AddComponent<Engine::MeshComponent>();
        mc->SetMesh(mesh);
        obj->GetTransform().SetPosition(x, 0.0f, 0.0f);
        obj->GetTransform().SetScale(Engine::Vec3(0.5f, 0.5f, 0.5f));
        return obj;
    };
    auto left = makeBox("Left", -0.8f);
    auto right = makeBox("Right", 0.8f);
    std::vector<Engine::GameObject*> objects = {left.get(), right.get()};

    const auto drawAndCount = [&](bool& leftLit, bool& rightLit) {
        fixture_.gl->BindFramebuffer(GL_FRAMEBUFFER, fbo);
        fixture_.gl->Viewport(0, 0, kSize, kSize);
        fixture_.gl->Enable(GL_DEPTH_TEST);
        fixture_.gl->DepthFunc(GL_GREATER);
        fixture_.gl->ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        fixture_.gl->ClearDepth(0.0);
        fixture_.gl->Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        (void)fixture_.context->GetAndResetDrawCallCount();
        renderer.RenderWithDepthPrePass(objects);
        fixture_.gl->Finish();
        const uint32_t draws = fixture_.context->GetAndResetDrawCallCount();
        std::vector<uint8_t> pixels(kSize * kSize * 4, 0);
        fixture_.gl->ReadBuffer(GL_COLOR_ATTACHMENT0);
        fixture_.gl->ReadPixels(0, 0, kSize, kSize, GL_RGBA,
                                GL_UNSIGNED_BYTE, pixels.data());
        leftLit = false;
        rightLit = false;
        for (int y = 0; y < kSize; ++y) {
            for (int x = 0; x < kSize; ++x) {
                const uint8_t* px = &pixels[(y * kSize + x) * 4];
                if (px[0] + px[1] + px[2] < 24) continue;
                if (x < kSize / 2) leftLit = true;
                else rightLit = true;
            }
        }
        return draws;
    };

    bool leftLit = false, rightLit = false;
    EXPECT_EQ(drawAndCount(leftLit, rightLit), 3u)
        << "pass 1 instance + 2 colour draws";
    EXPECT_TRUE(leftLit && rightLit)
        << "both cubes must pass the EQUAL-depth colour pass";
    EXPECT_EQ(renderer.GetLastInstancedBatchCount(), 1u);
    EXPECT_EQ(renderer.GetLastInstancedInstanceCount(), 2u);

    renderer.SetInstancingEnabled(false);
    EXPECT_EQ(drawAndCount(leftLit, rightLit), 4u)
        << "instancing off restores one depth draw per mesh";
    EXPECT_TRUE(leftLit && rightLit);
    EXPECT_EQ(renderer.GetLastInstancedBatchCount(), 0u);

    fixture_.gl->DeleteRenderbuffers(1, &depthRb);
    fixture_.gl->DeleteFramebuffers(1, &fbo);
    fixture_.gl->DeleteTextures(1, &colorTex);
}

TEST_F(GL46GraphicsTest, ObjectIdPassInstancesStaticMeshesWithPerEntityIds) {
    // 9.330: RenderObjectIds collapses consecutive static meshes that share
    // a GPU resource into one instanced pick draw while still writing each
    // entity's own ID (binding 7 stream).
    auto pickShader = fixture_.factory->CreateShader(
        "assets/shaders/mesh_pick.vert", "assets/shaders/pick.frag");
    ASSERT_TRUE(pickShader && pickShader->GetNativeHandle() != 0)
        << "mesh_pick/pick program failed to compile/link";

    GLuint fbo = 0, color0 = 0, ids = 0, depth = 0;
    fixture_.gl->GenFramebuffers(1, &fbo);
    fixture_.gl->BindFramebuffer(GL_FRAMEBUFFER, fbo);
    fixture_.gl->GenTextures(1, &color0);
    fixture_.gl->BindTexture(GL_TEXTURE_2D, color0);
    fixture_.gl->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kSize, kSize, 0,
                            GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    fixture_.gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                      GL_TEXTURE_2D, color0, 0);
    fixture_.gl->GenTextures(1, &ids);
    fixture_.gl->BindTexture(GL_TEXTURE_2D, ids);
    fixture_.gl->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32I, kSize, kSize, 0,
                            GL_RGBA_INTEGER, GL_INT, nullptr);
    fixture_.gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1,
                                      GL_TEXTURE_2D, ids, 0);
    fixture_.gl->GenRenderbuffers(1, &depth);
    fixture_.gl->BindRenderbuffer(GL_RENDERBUFFER, depth);
    fixture_.gl->RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24,
                                     kSize, kSize);
    fixture_.gl->FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                                         GL_RENDERBUFFER, depth);
    ASSERT_EQ(fixture_.gl->CheckFramebufferStatus(GL_FRAMEBUFFER),
              static_cast<GLenum>(GL_FRAMEBUFFER_COMPLETE));

    auto mesh = std::make_shared<Engine::Mesh>(Engine::Mesh::CreateCube(1.0f));
    auto makeBox = [&](const char* name, float x) {
        auto obj = std::make_shared<Engine::GameObject>(name);
        auto* mc = obj->AddComponent<Engine::MeshComponent>();
        mc->SetMesh(mesh);
        obj->GetTransform().SetPosition(x, 0.0f, 0.0f);
        obj->GetTransform().SetScale(Engine::Vec3(0.5f, 0.5f, 0.5f));
        return obj;
    };
    auto left = makeBox("Left", -0.8f);
    auto right = makeBox("Right", 0.8f);
    std::vector<Engine::GameObject*> objects = {left.get(), right.get()};
    const int leftId = static_cast<int>(left->GetID());
    const int rightId = static_cast<int>(right->GetID());
    ASSERT_GT(leftId, 0);
    ASSERT_GT(rightId, 0);

    Engine::PerspectiveCamera camera(60.0f, 1.0f, 0.1f, 100.0f);
    camera.SetPosition({0.0f, 0.0f, 6.0f});
    camera.LookAt({0.0f, 0.0f, 0.0f});
    Engine::MeshRenderer renderer(*fixture_.factory, *fixture_.context);
    renderer.SetCamera(&camera);

    const glm::mat4 view = glm::make_mat4(camera.GetViewMatrix().Data());
    const glm::mat4 proj = glm::make_mat4(camera.GetProjectionMatrix().Data());
    const auto pixelOf = [&](float worldX) {
        const glm::vec4 clip = proj * view * glm::vec4(worldX, 0.0f, 0.0f, 1.0f);
        const glm::vec3 ndc = glm::vec3(clip) / clip.w;
        return std::pair<int, int>(
            static_cast<int>((ndc.x * 0.5f + 0.5f) * (kSize - 1)),
            static_cast<int>((ndc.y * 0.5f + 0.5f) * (kSize - 1)));
    };
    const auto [leftPx, leftPy] = pixelOf(-0.8f);
    const auto [rightPx, rightPy] = pixelOf(0.8f);

    const auto readIdAt = [&](int x, int y) {
        fixture_.gl->BindFramebuffer(GL_FRAMEBUFFER, fbo);
        fixture_.gl->ReadBuffer(GL_COLOR_ATTACHMENT1);
        GLint out = 0;
        fixture_.gl->ReadPixels(x, y, 1, 1, GL_RED_INTEGER, GL_INT, &out);
        return static_cast<int>(out);
    };
    const auto draw = [&]() {
        fixture_.gl->BindFramebuffer(GL_FRAMEBUFFER, fbo);
        const GLenum buffers[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        fixture_.gl->DrawBuffers(2, buffers);
        fixture_.gl->Viewport(0, 0, kSize, kSize);
        const GLint sentinel[4] = {-7, -7, -7, -7};
        fixture_.gl->ClearBufferiv(GL_COLOR, 1, sentinel);
        fixture_.gl->ClearDepth(0.0);
        fixture_.gl->Clear(GL_DEPTH_BUFFER_BIT);
        fixture_.gl->Enable(GL_DEPTH_TEST);
        fixture_.gl->DepthFunc(GL_GREATER);
        (void)fixture_.context->GetAndResetDrawCallCount();
        const uint32_t draws = renderer.RenderObjectIds(objects, pickShader);
        fixture_.gl->Finish();
        return draws;
    };

    EXPECT_EQ(draw(), 1u) << "two static entities share one instanced pick";
    EXPECT_EQ(fixture_.context->GetAndResetDrawCallCount(), 1u);
    EXPECT_EQ(renderer.GetLastInstancedBatchCount(), 1u);
    EXPECT_EQ(renderer.GetLastInstancedInstanceCount(), 2u);
    EXPECT_EQ(readIdAt(leftPx, leftPy), leftId);
    EXPECT_EQ(readIdAt(rightPx, rightPy), rightId);

    renderer.SetInstancingEnabled(false);
    EXPECT_EQ(draw(), 2u);
    EXPECT_EQ(fixture_.context->GetAndResetDrawCallCount(), 2u);
    EXPECT_EQ(renderer.GetLastInstancedBatchCount(), 0u);
    EXPECT_EQ(readIdAt(leftPx, leftPy), leftId);
    EXPECT_EQ(readIdAt(rightPx, rightPy), rightId);

    fixture_.gl->BindFramebuffer(GL_FRAMEBUFFER, fixture_.fbo);
    fixture_.gl->DeleteRenderbuffers(1, &depth);
    fixture_.gl->DeleteTextures(1, &color0);
    fixture_.gl->DeleteTextures(1, &ids);
    fixture_.gl->DeleteFramebuffers(1, &fbo);
}

TEST_F(GL46GraphicsTest, VelocityPassInstancesStaticMeshes) {
    // 9.330: RenderVelocity collapses same-mesh static movers into one
    // instanced draw and reads per-instance current/previous models
    // (bindings 6/8) so motion vectors match the unbatched path.
    auto shader = fixture_.factory->CreateShader(
        "assets/shaders/velocity.vert", "assets/shaders/velocity.frag");
    ASSERT_TRUE(shader && shader->GetNativeHandle() != 0);

    constexpr int kTarget = 16;
    GLuint targetTex = 0, targetFbo = 0;
    fixture_.gl->GenTextures(1, &targetTex);
    fixture_.gl->BindTexture(GL_TEXTURE_2D, targetTex);
    fixture_.gl->TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, kTarget, kTarget, 0,
                            GL_RGBA, GL_FLOAT, nullptr);
    fixture_.gl->GenFramebuffers(1, &targetFbo);
    fixture_.gl->BindFramebuffer(GL_FRAMEBUFFER, targetFbo);
    fixture_.gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                      GL_TEXTURE_2D, targetTex, 0);
    ASSERT_EQ(fixture_.gl->CheckFramebufferStatus(GL_FRAMEBUFFER),
              static_cast<GLenum>(GL_FRAMEBUFFER_COMPLETE));

    Engine::MeshRenderer renderer(*fixture_.factory, *fixture_.context);
    auto mesh = std::make_shared<Engine::Mesh>();
    std::vector<Engine::Vertex3D> vertices(4);
    vertices[0].position = Engine::Vec3(-0.5f, -0.5f, 0.0f);
    vertices[1].position = Engine::Vec3(0.5f, -0.5f, 0.0f);
    vertices[2].position = Engine::Vec3(0.5f, 0.5f, 0.0f);
    vertices[3].position = Engine::Vec3(-0.5f, 0.5f, 0.0f);
    mesh->SetVertices(vertices);
    mesh->SetIndices({0, 1, 2, 0, 2, 3});
    auto makeMover = [&](const char* name, float x) {
        auto obj = std::make_shared<Engine::GameObject>(name);
        auto* mc = obj->AddComponent<Engine::MeshComponent>();
        mc->SetMesh(mesh);
        obj->GetTransform().SetPosition(x, 0.0f, 0.0f);
        return obj;
    };
    auto left = makeMover("Left", -0.5f);
    auto right = makeMover("Right", 0.5f);
    std::vector<Engine::GameObject*> objects = {left.get(), right.get()};
    const Engine::Mat4 identity;

    struct Sample { uint32_t draws; float leftVx; float rightVx; };
    const auto runFrame = [&]() -> Sample {
        fixture_.gl->BindFramebuffer(GL_FRAMEBUFFER, targetFbo);
        fixture_.gl->Viewport(0, 0, kTarget, kTarget);
        fixture_.gl->ClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        fixture_.gl->Clear(GL_COLOR_BUFFER_BIT);
        (void)fixture_.context->GetAndResetDrawCallCount();
        const uint32_t draws =
            renderer.RenderVelocity(objects, shader, identity, identity);
        fixture_.gl->Finish();
        float leftPx[4] = {0, 0, 0, 0};
        float rightPx[4] = {0, 0, 0, 0};
        fixture_.gl->ReadBuffer(GL_COLOR_ATTACHMENT0);
        fixture_.gl->ReadPixels(4, 8, 1, 1, GL_RGBA, GL_FLOAT, leftPx);
        fixture_.gl->ReadPixels(12, 8, 1, 1, GL_RGBA, GL_FLOAT, rightPx);
        return {draws, leftPx[0], rightPx[0]};
    };

    Sample first = runFrame();
    EXPECT_EQ(first.draws, 1u);
    EXPECT_EQ(fixture_.context->GetAndResetDrawCallCount(), 1u);
    EXPECT_EQ(renderer.GetLastInstancedBatchCount(), 1u);
    EXPECT_EQ(renderer.GetLastInstancedInstanceCount(), 2u);
    EXPECT_NEAR(first.leftVx, 0.0f, 1e-5f);
    EXPECT_NEAR(first.rightVx, 0.0f, 1e-5f);

    right->GetTransform().SetPosition(0.7f, 0.0f, 0.0f);
    Sample moved = runFrame();
    EXPECT_EQ(moved.draws, 1u);
    EXPECT_NEAR(moved.leftVx, 0.0f, 1e-4f);
    EXPECT_NEAR(moved.rightVx, 0.1f, 1e-4f)
        << "instanced previous model must produce +0.1 uv motion";

    renderer.SetInstancingEnabled(false);
    right->GetTransform().SetPosition(0.9f, 0.0f, 0.0f);
    Sample unbatched = runFrame();
    EXPECT_EQ(unbatched.draws, 2u);
    EXPECT_EQ(fixture_.context->GetAndResetDrawCallCount(), 2u);
    EXPECT_EQ(renderer.GetLastInstancedBatchCount(), 0u);
    EXPECT_NEAR(unbatched.leftVx, 0.0f, 1e-4f);
    EXPECT_NEAR(unbatched.rightVx, 0.1f, 1e-4f);

    fixture_.gl->BindFramebuffer(GL_FRAMEBUFFER, fixture_.fbo);
    fixture_.gl->DeleteFramebuffers(1, &targetFbo);
    fixture_.gl->DeleteTextures(1, &targetTex);
}

TEST_F(GL46GraphicsTest, GpuParticlesComputeUpdateWritesThroughRhi) {
    // 9.319: GPUParticleSystem no longer touches OpenGL directly; spawn +
    // update go through the persistent RHI particle buffer and a compute
    // PSO/dispatch. Verify gravity + floor bounce + age/lifetime kill by
    // reading the mapped storage back.
    Engine::GPUParticleConfig cfg;
    cfg.maxParticles = 8;
    cfg.spawnRate = 0.0f;
    cfg.lifetime = 5.0f;
    cfg.gravity = Engine::Vec3(0.0f, -10.0f, 0.0f);
    cfg.bounce = 0.25f;
    cfg.spawnArea = Engine::Vec3(0.0f, 0.0f, 0.0f);
    cfg.initialVelocity = Engine::Vec3(0.0f, 0.0f, 0.0f);
    cfg.particleSize = 1.0f;

    Engine::GPUParticleSystem particles;
    EXPECT_FALSE(particles.Initialize(cfg))
        << "device-less legacy overload must fail honestly";
    ASSERT_TRUE(particles.Initialize(*fixture_.device, cfg));
    ASSERT_NE(particles.GetParticleBuffer(), nullptr);
    particles.Spawn(1);
    auto* data = particles.GetParticleData();
    ASSERT_NE(data, nullptr);
    ASSERT_EQ(particles.GetActiveCount(), 1u);

    // Controlled particle: at y=2, moving +x, falls and hits the floor.
    data[0].position[0] = 0.0f;
    data[0].position[1] = 2.0f;
    data[0].position[2] = 0.0f;
    data[0].position[3] = 0.0f;
    data[0].velocity[0] = 1.0f;
    data[0].velocity[1] = 0.0f;
    data[0].velocity[2] = 0.0f;
    data[0].velocity[3] = 0.0f;
    data[0].color[0] = 1.0f;
    data[0].color[1] = 0.0f;
    data[0].color[2] = 0.0f;
    data[0].color[3] = 1.0f;
    data[0].size = 1.0f;
    data[0].lifetime = 5.0f;
    data[0].age = 0.0f;
    data[0].alive = 1u;

    particles.Update(0.5f);
    fixture_.device->WaitIdle();
    particles.GetParticleBuffer()->InvalidateForCpuRead();
    data = particles.GetParticleData();
    ASSERT_NE(data, nullptr);
    EXPECT_NEAR(data[0].age, 0.5f, 1e-5f);
    // velocity.y = -10*0.5 = -5; y = 2 - 2.5 -> clamped to 0; bounce = 5*0.25
    EXPECT_NEAR(data[0].position[0], 0.5f, 1e-4f);
    EXPECT_NEAR(data[0].position[1], 0.0f, 1e-4f);
    EXPECT_NEAR(data[0].velocity[1], 1.25f, 1e-4f);
    EXPECT_EQ(data[0].alive, 1u);

    // Lifetime expiry kills the particle on the next GPU update.
    data[0].lifetime = 0.6f;
    particles.Update(0.2f);
    fixture_.device->WaitIdle();
    data = particles.GetParticleData();
    ASSERT_NE(data, nullptr);
    EXPECT_EQ(data[0].alive, 0u);
    EXPECT_GE(data[0].age, 0.6f);
    particles.Shutdown();
}

TEST_F(GL46GraphicsTest, GpuParticlesDepthCollisionThroughRhiCompute) {
    // 9.331: compute update samples a scene depth texture (binding 1) via
    // RHI SetShaderResource + SetComputeMat4. A particle behind the sampled
    // surface moves half-way to the surface point and bounces vertically;
    // out-of-frustum / far-surface / disabled paths stay analytic.
    std::vector<float> nearDepth(4, 0.25f);
    std::vector<float> farDepth(4, 0.9f);
    auto nearTex = MakeConstantTexture(
        *fixture_.device, Format::D32_Float,
        reinterpret_cast<const uint8_t*>(nearDepth.data()), 2, 2);
    auto farTex = MakeConstantTexture(
        *fixture_.device, Format::D32_Float,
        reinterpret_cast<const uint8_t*>(farDepth.data()), 2, 2);
    ASSERT_NE(nearTex, nullptr);
    ASSERT_NE(farTex, nullptr);
    ASSERT_NE(dynamic_cast<GL46Texture*>(nearTex.get())->GetGLHandle(), 0u);

    Engine::GPUParticleConfig cfg;
    cfg.maxParticles = 4;
    cfg.spawnRate = 0.0f;
    cfg.lifetime = 5.0f;
    cfg.gravity = Engine::Vec3(0.0f, 0.0f, 0.0f);
    cfg.bounce = 0.25f;
    cfg.spawnArea = Engine::Vec3(0.0f, 0.0f, 0.0f);
    cfg.initialVelocity = Engine::Vec3(0.0f, 0.0f, 0.0f);
    cfg.particleSize = 1.0f;

    Engine::GPUParticleSystem particles;
    ASSERT_TRUE(particles.Initialize(*fixture_.device, cfg));
    ASSERT_NE(particles.GetParticleBuffer(), nullptr);
    particles.Spawn(2);
    auto* data = particles.GetParticleData();
    ASSERT_NE(data, nullptr);
    const auto resetParticle = [&](int index, float x, float vy) {
        data[index].position[0] = x;
        data[index].position[1] = 0.8f;
        data[index].position[2] = 0.0f;
        data[index].position[3] = 0.0f;
        data[index].velocity[0] = 0.0f;
        data[index].velocity[1] = vy;
        data[index].velocity[2] = 0.0f;
        data[index].velocity[3] = 0.0f;
        data[index].color[0] = 1.0f;
        data[index].color[1] = 0.0f;
        data[index].color[2] = 0.0f;
        data[index].color[3] = 1.0f;
        data[index].size = 1.0f;
        data[index].lifetime = 5.0f;
        data[index].age = 0.0f;
        data[index].alive = 1u;
    };
    const auto step = [&](float dt) {
        particles.Update(dt);
        fixture_.device->WaitIdle();
        particles.GetParticleBuffer()->InvalidateForCpuRead();
        data = particles.GetParticleData();
        return data;
    };
    const Engine::Mat4 identity;

    // Particle 0 (uv inside, behind surface): z 0 -> mix(0, -0.5, 0.5).
    // Particle 1 (ndc x = 3 -> uv.x = 2, off-screen): no collision.
    resetParticle(0, 0.0f, 0.0f);
    resetParticle(1, 3.0f, 0.0f);
    particles.SetDepthCollision(nearTex.get(), identity, true);
    data = step(0.5f);
    EXPECT_NEAR(data[0].position[1], 0.8f, 1e-4f);
    EXPECT_NEAR(data[0].position[2], -0.25f, 1e-4f)
        << "particle should move half-way to the depth surface";
    EXPECT_NEAR(data[1].position[2], 0.0f, 1e-5f)
        << "off-screen particle keeps analytic position";

    // Vertical bounce on collision: |vy| * bounce. Keep the post-step
    // position inside the NDC frustum so the depth sample applies.
    resetParticle(0, 0.0f, 2.0f);
    data[0].position[1] = 0.0f;
    step(0.25f);
    EXPECT_NEAR(data[0].position[1], 0.5f, 1e-4f);
    EXPECT_NEAR(data[0].position[2], -0.25f, 1e-4f);
    EXPECT_NEAR(data[0].velocity[1], 0.5f, 1e-4f)
        << "collision bounce should use abs(vy) * u_Bounce";

    // Surface farther than the particle: no collision.
    resetParticle(0, 0.0f, 0.0f);
    particles.SetDepthCollision(farTex.get(), identity, true);
    step(0.1f);
    EXPECT_NEAR(data[0].position[2], 0.0f, 1e-5f);

    // Explicitly disabled: near depth must not act.
    resetParticle(0, 0.0f, 0.0f);
    particles.SetDepthCollision(nearTex.get(), identity, false);
    step(0.1f);
    EXPECT_NEAR(data[0].position[2], 0.0f, 1e-5f);
    EXPECT_FALSE(particles.IsDepthCollisionEnabled());
    particles.Shutdown();
}

TEST_F(GL46GraphicsTest, GpuParticlesRenderThroughRhi) {
    // 9.319: instanced billboard render through an RHI graphics PSO and
    // DrawIndexedInstanced reading the particle buffer from binding 0.
    Engine::GPUParticleConfig cfg;
    cfg.maxParticles = 8;
    cfg.spawnRate = 0.0f;
    cfg.lifetime = 5.0f;
    cfg.gravity = Engine::Vec3(0.0f, 0.0f, 0.0f);
    cfg.spawnArea = Engine::Vec3(0.0f, 0.0f, 0.0f);
    cfg.initialVelocity = Engine::Vec3(0.0f, 0.0f, 0.0f);
    cfg.particleSize = 1.0f;

    Engine::GPUParticleSystem particles;
    ASSERT_TRUE(particles.Initialize(*fixture_.device, cfg));
    particles.Spawn(1);
    auto* data = particles.GetParticleData();
    ASSERT_NE(data, nullptr);
    data[0].position[0] = 0.0f;
    data[0].position[1] = 0.0f;
    data[0].position[2] = 0.0f;
    data[0].position[3] = 0.0f;
    data[0].velocity[0] = 0.0f;
    data[0].velocity[1] = 0.0f;
    data[0].velocity[2] = 0.0f;
    data[0].color[0] = 1.0f;
    data[0].color[1] = 0.0f;
    data[0].color[2] = 0.0f;
    data[0].color[3] = 1.0f;
    data[0].size = 1.0f;
    data[0].lifetime = 5.0f;
    data[0].age = 0.0f;
    data[0].alive = 1u;

    const Engine::Mat4 identity;
    fixture_.ClearBlack();
    fixture_.gl->BindFramebuffer(GL_FRAMEBUFFER, fixture_.fbo);
    fixture_.gl->Viewport(0, 0, kSize, kSize);
    particles.Render(identity);
    fixture_.gl->Finish();

    const auto center = fixture_.ReadPixel(kSize / 2, kSize / 2);
    EXPECT_GT(center[0], 220) << "particle center should be red, R=" << (int)center[0];
    EXPECT_LT(center[1], 24) << "G=" << (int)center[1];
    EXPECT_LT(center[2], 24) << "B=" << (int)center[2];
    const auto corner = fixture_.ReadPixel(8, 8);
    EXPECT_LT(corner[0], 8) << "outside billboard should stay black";
    particles.Shutdown();
}

TEST_F(GL46GraphicsTest, DofCocPixel) {
    Rendering::PostProcessPipeline pipeline;
    ASSERT_TRUE(pipeline.Initialize(*fixture_.device));
    auto* pso = pipeline.GetPSO(Rendering::PostProcessEffect::DepthOfField);
    ASSERT_NE(pso, nullptr);

    std::vector<float> depth(64, 0.75f);
    auto tex = MakeConstantTexture(*fixture_.device, Format::D32_Float,
                                   reinterpret_cast<const uint8_t*>(depth.data()),
                                   8, 8);
    ASSERT_NE(dynamic_cast<GL46Texture*>(tex.get())->GetGLHandle(), 0u);

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetShaderResource(0, 0, tex.get());
    cmd->SetGraphicsFloat("u_FocusDistance", 0.5f);
    cmd->SetGraphicsFloat("u_FocusRange", 0.5f);
    cmd->SetPipelineState(pso);
    cmd->Draw(3, 0);
    cmd->End();
    fixture_.gl->Finish();

    // coc = |0.75 - 0.5| / 0.5 = 0.5 -> R channel ~128.
    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_NEAR(px[0], 128, 4) << "R got " << (int)px[0];
}

TEST_F(GL46GraphicsTest, DeferredShadowOccludesDirectional) {
    Rendering::DeferredLightingPass pass;
    ASSERT_TRUE(pass.Initialize(*fixture_.device));

    auto makeTex = [&](Format fmt, const void* data, uint32_t layers = 1) {
        TextureDesc td;
        td.width = 8;
        td.height = 8;
        td.arrayLayers = layers;
        td.format = fmt;
        td.initialData = data;
        return fixture_.device->CreateTexture(td);
    };
    std::vector<uint8_t> albedo(8 * 8 * 4, 255);
    std::vector<uint8_t> emissive(8 * 8 * 4, 0);
    std::vector<uint8_t> normalRough(8 * 8 * 4);
    for (int i = 0; i < 64; ++i) {
        normalRough[i * 4 + 0] = 128;
        normalRough[i * 4 + 1] = 255;
        normalRough[i * 4 + 2] = 128;
        normalRough[i * 4 + 3] = 255;
    }
    std::vector<float> depth(64, 0.5f);
    std::vector<float> shadowDepth(64, 0.1f); // nearer than receiver -> full shadow
    auto tAlbedo = makeTex(Format::RGBA8_UNorm, albedo.data());
    auto tNormal = makeTex(Format::RGBA8_UNorm, normalRough.data());
    auto tEmissive = makeTex(Format::RGBA8_UNorm, emissive.data());
    auto tDepth = makeTex(Format::D32_Float, depth.data());
    auto tShadow = makeTex(Format::D32_Float, shadowDepth.data(), 4);
    ASSERT_NE(dynamic_cast<GL46Texture*>(tShadow.get())->GetGLHandle(), 0u);

    Rendering::GPULight light{};
    light.direction = Engine::Vec3(0.0f, -1.0f, 0.0f);
    light.color = Engine::Vec4(1.0f, 0.0f, 0.0f, 1.0f);
    light.type = 0;

    Rendering::CSMUBOData csm{};
    csm.cascades[0].splitDepth = 1000000.0f;
    csm.cascadeCount = 1;
    csm.shadowMapSize = 1024.0f;
    csm.shadowBias = 0.005f;

    const float identity[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetShaderResource(1, 0, tAlbedo.get());
    cmd->SetShaderResource(1, 1, tNormal.get());
    cmd->SetShaderResource(1, 2, tEmissive.get());
    cmd->SetShaderResource(1, 3, tDepth.get());
    cmd->SetShaderResource(1, 4, tShadow.get());
    cmd->SetGraphicsVec3("u_ViewPos", 0.0f, 0.0f, 5.0f);
    cmd->SetGraphicsVec3("u_AmbientColor", 0.0f, 0.0f, 0.0f);
    cmd->SetGraphicsMat4("u_View", identity);
    cmd->SetGraphicsMat4("u_Proj", identity);
    cmd->SetGraphicsMat4("u_InvProj", identity);
    pass.Execute(*cmd, &light, 1, &csm);
    cmd->End();
    fixture_.gl->Finish();

    // Same scene as DeferredDirectionalLightPixel but every PCF tap
    // sees depth 0.1 < receiver 0.495 -> shadow=1 -> Lo *= (1-0.8).
    // Unshadowed center R was ~78 (see mirror math there): expect ~16.
    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_NEAR(px[0], 16, 6) << "R got " << (int)px[0];
    EXPECT_LT(px[1], 8) << "G got " << (int)px[1];
    EXPECT_LT(px[2], 8) << "B got " << (int)px[2];
}

TEST_F(GL46GraphicsTest, TextureArraySampleLayer0) {
    GraphicsPSODesc desc = GraphicsPSODesc::DefaultUI();
    desc.vertexShader = SID("gl46_tex_vs");
    desc.pixelShader = SID("gl46_arr_ps");
    desc.depthStencil.depthTest = false;
    desc.depthStencil.depthWrite = false;
    desc.rasterizer.cullMode = CullMode::None;
    auto pso = fixture_.device->CreateGraphicsPSO(desc);
    ASSERT_NE(dynamic_cast<GL46PipelineState*>(pso.get())->program, 0u);

    std::vector<float> shadowDepth(64, 0.1f);
    TextureDesc td;
    td.width = 8;
    td.height = 8;
    td.arrayLayers = 4;
    td.format = Format::D32_Float;
    td.initialData = shadowDepth.data();
    auto tShadow = fixture_.device->CreateTexture(td);
    ASSERT_NE(dynamic_cast<GL46Texture*>(tShadow.get())->GetGLHandle(), 0u);

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetPipelineState(pso.get());
    cmd->SetShaderResource(1, 0, tShadow.get());
    cmd->Draw(3, 0);
    cmd->End();
    fixture_.gl->Finish();

    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_NEAR(px[0], 26, 4) << "R got " << (int)px[0]; // 0.1 * 255
}

TEST_F(GL46GraphicsTest, BloomDownsampleConstantPixel) {
    Rendering::PostProcessPipeline pipeline;
    ASSERT_TRUE(pipeline.Initialize(*fixture_.device));
    auto* pso = pipeline.GetPSO(Rendering::PostProcessEffect::Bloom_Downsample);
    ASSERT_NE(pso, nullptr);

    uint8_t color[8 * 8 * 4];
    for (int i = 0; i < 64; ++i) {
        color[i * 4 + 0] = 80;
        color[i * 4 + 1] = 160;
        color[i * 4 + 2] = 240;
        color[i * 4 + 3] = 255;
    }
    auto tex = MakeConstantTexture(*fixture_.device, Format::RGBA8_UNorm, color, 8, 8);
    ASSERT_NE(tex, nullptr);

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetShaderResource(0, 0, tex.get());
    cmd->SetGraphicsVec2("u_TexelSize", 1.0f / 8.0f, 1.0f / 8.0f);
    cmd->SetPipelineState(pso);
    cmd->Draw(3, 0);
    cmd->End();
    fixture_.gl->Finish();

    // All four Kawase taps land on the same texel color -> average == input.
    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_NEAR(px[0], 80, 2) << "R got " << (int)px[0];
    EXPECT_NEAR(px[1], 160, 2) << "G got " << (int)px[1];
    EXPECT_NEAR(px[2], 240, 2) << "B got " << (int)px[2];
}

TEST_F(GL46GraphicsTest, BloomUpsampleAddsScaledHighPixel) {
    Rendering::PostProcessPipeline pipeline;
    ASSERT_TRUE(pipeline.Initialize(*fixture_.device));
    auto* pso = pipeline.GetPSO(Rendering::PostProcessEffect::Bloom_Upsample);
    ASSERT_NE(pso, nullptr);

    uint8_t low[8 * 8 * 4], high[8 * 8 * 4];
    for (int i = 0; i < 64; ++i) {
        low[i * 4 + 0] = 40;  low[i * 4 + 1] = 80;  low[i * 4 + 2] = 120; low[i * 4 + 3] = 255;
        high[i * 4 + 0] = 100; high[i * 4 + 1] = 140; high[i * 4 + 2] = 60; high[i * 4 + 3] = 255;
    }
    auto tLow = MakeConstantTexture(*fixture_.device, Format::RGBA8_UNorm, low, 8, 8);
    auto tHigh = MakeConstantTexture(*fixture_.device, Format::RGBA8_UNorm, high, 8, 8);
    ASSERT_NE(tLow, nullptr);
    ASSERT_NE(tHigh, nullptr);

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetShaderResource(0, 0, tLow.get());
    cmd->SetShaderResource(0, 1, tHigh.get());
    cmd->SetGraphicsFloat("u_Intensity", 0.5f);
    cmd->SetPipelineState(pso);
    cmd->Draw(3, 0);
    cmd->End();
    fixture_.gl->Finish();

    // low + high * 0.5 (operand order locked: bindings 0/1 distinct).
    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_NEAR(px[0], 90, 3) << "R got " << (int)px[0];
    EXPECT_NEAR(px[1], 150, 3) << "G got " << (int)px[1];
    EXPECT_NEAR(px[2], 150, 3) << "B got " << (int)px[2];
}

TEST_F(GL46GraphicsTest, BloomCompositeAddsScaledBloomPixel) {
    Rendering::PostProcessPipeline pipeline;
    ASSERT_TRUE(pipeline.Initialize(*fixture_.device));
    auto* pso = pipeline.GetPSO(Rendering::PostProcessEffect::Bloom_Composite);
    ASSERT_NE(pso, nullptr);

    uint8_t scene[8 * 8 * 4], bloom[8 * 8 * 4];
    for (int i = 0; i < 64; ++i) {
        scene[i * 4 + 0] = 50; scene[i * 4 + 1] = 80; scene[i * 4 + 2] = 110; scene[i * 4 + 3] = 255;
        bloom[i * 4 + 0] = 60; bloom[i * 4 + 1] = 90; bloom[i * 4 + 2] = 120; bloom[i * 4 + 3] = 255;
    }
    auto tScene = MakeConstantTexture(*fixture_.device, Format::RGBA8_UNorm, scene, 8, 8);
    auto tBloom = MakeConstantTexture(*fixture_.device, Format::RGBA8_UNorm, bloom, 8, 8);
    ASSERT_NE(tScene, nullptr);
    ASSERT_NE(tBloom, nullptr);

    Rendering::PostProcessUBO params;
    params.bloomIntensity = 0.5f;

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    pipeline.UploadParams(*cmd, params);
    cmd->SetShaderResource(0, 0, tScene.get());
    cmd->SetShaderResource(0, 1, tBloom.get());
    cmd->SetPipelineState(pso);
    cmd->Draw(3, 0);
    cmd->End();
    fixture_.gl->Finish();

    // scene + bloom * bloomIntensity(UBO).
    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_NEAR(px[0], 80, 3) << "R got " << (int)px[0];
    EXPECT_NEAR(px[1], 125, 3) << "G got " << (int)px[1];
    EXPECT_NEAR(px[2], 170, 3) << "B got " << (int)px[2];
}

TEST_F(GL46GraphicsTest, BloomChainExtractDownUpCompositePixel) {
    // End-to-end bloom chain through real intermediate render targets.
    // ExecuteBloom itself is only a stage sequencer (target/texture
    // switching is the caller's job, e.g. a RenderGraph pass); this
    // test performs that switching the way a pass would: per-stage
    // FBO (wrapping a device texture) + viewport + source bindings.
    Rendering::PostProcessPipeline pipeline;
    ASSERT_TRUE(pipeline.Initialize(*fixture_.device));

    GraphicsPSODesc extractDesc = GraphicsPSODesc::DefaultUI();
    extractDesc.vertexShader = SID("post_fullscreen_vs");
    extractDesc.pixelShader = SID("post_bloom_extract");
    extractDesc.blend.enable = false;
    extractDesc.depthStencil.depthTest = false;
    extractDesc.depthStencil.depthWrite = false;
    extractDesc.rasterizer.cullMode = CullMode::None;
    auto extractPso = fixture_.device->CreateGraphicsPSO(extractDesc);
    ASSERT_NE(dynamic_cast<GL46PipelineState*>(extractPso.get())->program, 0u);

    uint8_t scene[8 * 8 * 4];
    for (int i = 0; i < 64; ++i) {
        scene[i * 4 + 0] = 200;
        scene[i * 4 + 1] = 100;
        scene[i * 4 + 2] = 50;
        scene[i * 4 + 3] = 255;
    }
    auto tScene = MakeConstantTexture(*fixture_.device, Format::RGBA8_UNorm, scene, 8, 8);
    auto tExtract = MakeConstantTexture(*fixture_.device, Format::RGBA8_UNorm, nullptr, 8, 8);
    auto tDown = MakeConstantTexture(*fixture_.device, Format::RGBA8_UNorm, nullptr, 8, 8);
    auto tUp = MakeConstantTexture(*fixture_.device, Format::RGBA8_UNorm, nullptr, 8, 8);
    ASSERT_NE(tExtract, nullptr);
    ASSERT_NE(tScene, nullptr);

    const auto makeFbo = [&](const std::shared_ptr<IRHITexture>& tex) {
        auto* glTex = dynamic_cast<GL46Texture*>(tex.get());
        EXPECT_NE(glTex, nullptr);
        EXPECT_NE(glTex->GetGLHandle(), 0u);
        GLuint fbo = 0;
        fixture_.gl->GenFramebuffers(1, &fbo);
        fixture_.gl->BindFramebuffer(GL_FRAMEBUFFER, fbo);
        fixture_.gl->FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                                          GL_TEXTURE_2D, glTex->GetGLHandle(), 0);
        const GLenum status = fixture_.gl->CheckFramebufferStatus(GL_FRAMEBUFFER);
        EXPECT_EQ(status, GL_FRAMEBUFFER_COMPLETE);
        return fbo;
    };
    const GLuint fboExtract = makeFbo(tExtract);
    const GLuint fboDown = makeFbo(tDown);
    const GLuint fboUp = makeFbo(tUp);

    Rendering::PostProcessUBO extractParams;
    extractParams.bloomThreshold = 0.25f;
    extractParams.bloomIntensity = 2.0f;
    Rendering::PostProcessUBO compositeParams;
    compositeParams.bloomIntensity = 1.0f;

    const auto viewport8 = [] {
        Viewport vp;
        vp.x = 0.0f; vp.y = 0.0f; vp.width = 8.0f; vp.height = 8.0f;
        return vp;
    };
    const auto viewportFull = [] {
        Viewport vp;
        vp.x = 0.0f; vp.y = 0.0f; vp.width = 128.0f; vp.height = 128.0f;
        return vp;
    };

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    // Stage 1: Extract (scene -> tExtract), intensity 2 via UBO.
    cmd->BindNativeFramebuffer(fboExtract);
    cmd->SetViewport(viewport8());
    pipeline.UploadParams(*cmd, extractParams);
    cmd->SetShaderResource(0, 0, tScene.get());
    cmd->SetPipelineState(extractPso.get());
    cmd->Draw(3, 0);
    // Render-target -> sampler transitions between stages: on this
    // driver (RTX 3070 Laptop, NVIDIA 621.47) a GL memory barrier
    // alone is NOT sufficient — back-to-back submission samples the
    // just-written texture as black; draining the queue (Finish) at
    // the boundary makes each stage read its predecessor correctly
    // (verified: barrier-only variant fails with pure-scene output).
    // A GL46 RenderGraph must respect the same pass-boundary drain
    // when chaining render targets into samplers.
    const auto passBoundary = [&] {
        ResourceBarrierDesc barrier;
        barrier.type = ResourceBarrierDesc::Type::Transition;
        cmd->ResourceBarrier(1, &barrier);
        fixture_.gl->Finish();
    };
    passBoundary();
    // Stage 2: Downsample (tExtract -> tDown); constant input passes through.
    cmd->BindNativeFramebuffer(fboDown);
    cmd->SetViewport(viewport8());
    cmd->SetShaderResource(0, 0, tExtract.get());
    cmd->SetGraphicsVec2("u_TexelSize", 1.0f / 8.0f, 1.0f / 8.0f);
    cmd->SetPipelineState(pipeline.GetPSO(Rendering::PostProcessEffect::Bloom_Downsample));
    cmd->Draw(3, 0);
    passBoundary();
    // Stage 3: Upsample (low=tDown + high=tExtract * 1) -> tUp.
    cmd->BindNativeFramebuffer(fboUp);
    cmd->SetViewport(viewport8());
    cmd->SetShaderResource(0, 0, tDown.get());
    cmd->SetShaderResource(0, 1, tExtract.get());
    cmd->SetGraphicsFloat("u_Intensity", 1.0f);
    cmd->SetPipelineState(pipeline.GetPSO(Rendering::PostProcessEffect::Bloom_Upsample));
    cmd->Draw(3, 0);
    passBoundary();
    // Stage 4: Composite (scene + tUp * 1) -> fixture FBO.
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetViewport(viewportFull());
    pipeline.UploadParams(*cmd, compositeParams);
    cmd->SetShaderResource(0, 0, tScene.get());
    cmd->SetShaderResource(0, 1, tUp.get());
    cmd->SetPipelineState(pipeline.GetPSO(Rendering::PostProcessEffect::Bloom_Composite));
    cmd->Draw(3, 0);
    cmd->End();
    fixture_.gl->Finish();

    fixture_.gl->DeleteFramebuffers(1, &fboExtract);
    fixture_.gl->DeleteFramebuffers(1, &fboDown);
    fixture_.gl->DeleteFramebuffers(1, &fboUp);

    // Mirror the chain in float, including 8-bit quantization at each
    // intermediate store (extract, then down==extract, up==2*extract).
    const auto q8 = [](double v) {
        return static_cast<double>(static_cast<int>(std::min(1.0, std::max(0.0, v)) * 255.0 + 0.5)) / 255.0;
    };
    const double s[3] = {200.0 / 255.0, 100.0 / 255.0, 50.0 / 255.0};
    const double lum = s[0] * 0.2126 + s[1] * 0.7152 + s[2] * 0.0722;
    const double amount = std::min(1.0, std::max(0.0, lum - 0.25));
    double want[3];
    for (int c = 0; c < 3; ++c) {
        const double extracted = q8(s[c] * amount * 2.0); // extract store; down passes through
        const double up = q8(extracted + extracted);      // up store (intensity 1)
        want[c] = std::min(1.0, s[c] + up) * 255.0;        // composite, intensity 1
    }
    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_NEAR(px[0], want[0], 4) << "R got " << (int)px[0] << " want " << want[0];
    EXPECT_NEAR(px[1], want[1], 4) << "G got " << (int)px[1] << " want " << want[1];
    EXPECT_NEAR(px[2], want[2], 4) << "B got " << (int)px[2] << " want " << want[2];
}

namespace {

// C++ mirror of the deferred FS response (red channel, unit
// radiance) for the constant GBuffer used below: octahedral normal
// (128,255) -> N~up, roughness 128/255, white albedo, view position
// (0,0,5), world position (wx, wy, 0) under identity matrices.
double MirrorDeferredRed(double wx, double wy, const double L[3]) {
    double N[3] = {128.0 / 255.0 * 2.0 - 1.0, 1.0, 0.0};
    N[2] = 1.0 - std::abs(N[0]) - std::abs(N[1]);
    const double nLen = std::sqrt(N[0] * N[0] + N[1] * N[1] + N[2] * N[2]);
    N[0] /= nLen; N[1] /= nLen; N[2] /= nLen;
    double V[3] = {-wx, -wy, 5.0};
    const double vLen = std::sqrt(V[0] * V[0] + V[1] * V[1] + V[2] * V[2]);
    V[0] /= vLen; V[1] /= vLen; V[2] /= vLen;
    double H[3] = {V[0] + L[0], V[1] + L[1], V[2] + L[2]};
    const double hLen = std::sqrt(H[0] * H[0] + H[1] * H[1] + H[2] * H[2]);
    H[0] /= hLen; H[1] /= hLen; H[2] /= hLen;
    const double roughness = 128.0 / 255.0;
    const double a = roughness * roughness;
    const double ndh = std::max(N[0] * H[0] + N[1] * H[1] + N[2] * H[2], 0.0);
    const double denom = ndh * ndh * (a * a - 1.0) + 1.0;
    const double ndf = a * a / (3.141592653589793 * denom * denom);
    const double r_ = roughness + 1.0;
    const double k = r_ * r_ / 8.0;
    const auto g1 = [k](double v) { return v / (v * (1.0 - k) + k); };
    const double ndv = std::max(N[0] * V[0] + N[1] * V[1] + N[2] * V[2], 0.0);
    const double ndl = std::max(N[0] * L[0] + N[1] * L[1] + N[2] * L[2], 0.0);
    const double G = g1(ndv) * g1(ndl);
    const double hv = std::max(H[0] * V[0] + H[1] * V[1] + H[2] * V[2], 0.0);
    const double F = 0.04 + 0.96 * std::pow(1.0 - hv, 5.0);
    const double spec = ndf * G * F / std::max(4.0 * ndv * ndl, 0.001);
    const double diff = (1.0 - F) / 3.141592653589793;
    return (diff + spec) * ndl;
}

double DeferredAttenuation(double dist, double range) {
    const double ratio = dist / range;
    double attenuation = 1.0 / (dist * dist + 1.0);
    attenuation *= std::min(1.0, std::max(0.0, 1.0 - ratio * ratio * ratio * ratio));
    return attenuation * attenuation;
}

} // namespace

TEST_F(GL46GraphicsTest, DeferredPointLightPixel) {
    Rendering::DeferredLightingPass pass;
    ASSERT_TRUE(pass.Initialize(*fixture_.device));

    auto makeTex = [&](Format fmt, const void* data) {
        TextureDesc td;
        td.width = 8;
        td.height = 8;
        td.format = fmt;
        td.initialData = data;
        return fixture_.device->CreateTexture(td);
    };
    std::vector<uint8_t> albedo(8 * 8 * 4, 255);
    std::vector<uint8_t> emissive(8 * 8 * 4, 0);
    std::vector<uint8_t> normalRough(8 * 8 * 4);
    for (int i = 0; i < 64; ++i) {
        normalRough[i * 4 + 0] = 128;
        normalRough[i * 4 + 1] = 255;
        normalRough[i * 4 + 2] = 128;
        normalRough[i * 4 + 3] = 255;
    }
    std::vector<float> depth(64, 0.5f);
    auto tAlbedo = makeTex(Format::RGBA8_UNorm, albedo.data());
    auto tNormal = makeTex(Format::RGBA8_UNorm, normalRough.data());
    auto tEmissive = makeTex(Format::RGBA8_UNorm, emissive.data());
    auto tDepth = makeTex(Format::D32_Float, depth.data());

    Rendering::GPULight light{};
    light.position = Engine::Vec3(0.0f, 1.0f, 0.0f);
    light.color = Engine::Vec4(1.0f, 0.0f, 0.0f, 2.0f); // red, intensity 2
    light.range = 10.0f;
    light.type = 1; // Point

    const float identity[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetShaderResource(1, 0, tAlbedo.get());
    cmd->SetShaderResource(1, 1, tNormal.get());
    cmd->SetShaderResource(1, 2, tEmissive.get());
    cmd->SetShaderResource(1, 3, tDepth.get());
    cmd->SetGraphicsVec3("u_ViewPos", 0.0f, 0.0f, 5.0f);
    cmd->SetGraphicsVec3("u_AmbientColor", 0.0f, 0.0f, 0.0f);
    cmd->SetGraphicsMat4("u_View", identity);
    cmd->SetGraphicsMat4("u_Proj", identity);
    cmd->SetGraphicsMat4("u_InvProj", identity);
    pass.Execute(*cmd, &light, 1, nullptr);
    cmd->End();
    fixture_.gl->Finish();

    const double wx = 64.5 / 128.0 * 2.0 - 1.0;
    const double wy = 64.5 / 128.0 * 2.0 - 1.0;
    const double lv[3] = {0.0 - wx, 1.0 - wy, 0.0};
    const double dist = std::sqrt(lv[0] * lv[0] + lv[1] * lv[1] + lv[2] * lv[2]);
    const double L[3] = {lv[0] / dist, lv[1] / dist, lv[2] / dist};
    const double expectedR =
        MirrorDeferredRed(wx, wy, L) * DeferredAttenuation(dist, 10.0) * 2.0 * 255.0;

    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_NEAR(px[0], expectedR, 4) << "R got " << (int)px[0] << " want " << expectedR;
    EXPECT_LT(px[1], 8) << "G got " << (int)px[1];
    EXPECT_LT(px[2], 8) << "B got " << (int)px[2];
}

TEST_F(GL46GraphicsTest, DeferredSpotLightPixel) {
    Rendering::DeferredLightingPass pass;
    ASSERT_TRUE(pass.Initialize(*fixture_.device));

    auto makeTex = [&](Format fmt, const void* data) {
        TextureDesc td;
        td.width = 8;
        td.height = 8;
        td.format = fmt;
        td.initialData = data;
        return fixture_.device->CreateTexture(td);
    };
    std::vector<uint8_t> albedo(8 * 8 * 4, 255);
    std::vector<uint8_t> emissive(8 * 8 * 4, 0);
    std::vector<uint8_t> normalRough(8 * 8 * 4);
    for (int i = 0; i < 64; ++i) {
        normalRough[i * 4 + 0] = 128;
        normalRough[i * 4 + 1] = 255;
        normalRough[i * 4 + 2] = 128;
        normalRough[i * 4 + 3] = 255;
    }
    std::vector<float> depth(64, 0.5f);
    auto tAlbedo = makeTex(Format::RGBA8_UNorm, albedo.data());
    auto tNormal = makeTex(Format::RGBA8_UNorm, normalRough.data());
    auto tEmissive = makeTex(Format::RGBA8_UNorm, emissive.data());
    auto tDepth = makeTex(Format::D32_Float, depth.data());

    Rendering::GPULight light{};
    light.position = Engine::Vec3(0.0f, 2.0f, 0.0f);
    light.direction = Engine::Vec3(0.8f, -1.0f, 0.0f); // tilted off-axis
    light.color = Engine::Vec4(1.0f, 0.0f, 0.0f, 50.0f);
    light.range = 100.0f;
    light.spotInnerAngle = 0.9f; // cos(inner)
    light.spotOuterAngle = 0.7f; // cos(outer)
    light.type = 2;              // Spot

    const float identity[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetShaderResource(1, 0, tAlbedo.get());
    cmd->SetShaderResource(1, 1, tNormal.get());
    cmd->SetShaderResource(1, 2, tEmissive.get());
    cmd->SetShaderResource(1, 3, tDepth.get());
    cmd->SetGraphicsVec3("u_ViewPos", 0.0f, 0.0f, 5.0f);
    cmd->SetGraphicsVec3("u_AmbientColor", 0.0f, 0.0f, 0.0f);
    cmd->SetGraphicsMat4("u_View", identity);
    cmd->SetGraphicsMat4("u_Proj", identity);
    cmd->SetGraphicsMat4("u_InvProj", identity);
    pass.Execute(*cmd, &light, 1, nullptr);
    cmd->End();
    fixture_.gl->Finish();

    const double wx = 64.5 / 128.0 * 2.0 - 1.0;
    const double wy = 64.5 / 128.0 * 2.0 - 1.0;
    const double lv[3] = {0.0 - wx, 2.0 - wy, 0.0};
    const double dist = std::sqrt(lv[0] * lv[0] + lv[1] * lv[1] + lv[2] * lv[2]);
    const double L[3] = {lv[0] / dist, lv[1] / dist, lv[2] / dist};
    const double dirLen = std::sqrt(0.8 * 0.8 + 1.0);
    const double cosAngle =
        (-L[0]) * (0.8 / dirLen) + (-L[1]) * (-1.0 / dirLen) + (-L[2]) * 0.0;
    double t = (cosAngle - 0.7) / (0.9 - 0.7);
    t = std::min(1.0, std::max(0.0, t));
    const double spotFactor = t * t * (3.0 - 2.0 * t);
    const double expectedR = MirrorDeferredRed(wx, wy, L) *
                             DeferredAttenuation(dist, 100.0) * spotFactor * 50.0 * 255.0;

    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_NEAR(px[0], expectedR, 4) << "R got " << (int)px[0] << " want " << expectedR;
    EXPECT_LT(px[1], 8) << "G got " << (int)px[1];
    EXPECT_LT(px[2], 8) << "B got " << (int)px[2];
}

TEST_F(GL46GraphicsTest, PhysicsDebugAdaptersRasterizeIntoFrame) {
    // Pixel proof for the consolidated T-5 physics adapters in
    // buffered mode (9.262): segments submitted outside the
    // DebugDraw frame window replay inside it and rasterize.
    using DebugDrawService = Engine::Rendering::DebugDraw::DebugDraw;
    using DebugStatus = Engine::Rendering::DebugDraw::Status;

    auto renderer =
        std::make_unique<Engine::Rendering::DebugDraw::OpenGL46DebugDrawRenderer>(
            *fixture_.gl, fixture_.context.get());
    DebugDrawService service;
    ASSERT_EQ(service.Initialize(std::move(renderer)), DebugStatus::Ok);

    Engine::Rendering::DebugDraw::PhysicsDebugDrawAdapter3D adapter3(service);
    adapter3.SetBuffered(true);
    Engine::Rendering::DebugDraw::PhysicsDebugDrawAdapter2D adapter2(service);
    adapter2.SetBuffered(true);

    // Submissions happen BEFORE BeginFrame (like physics Step).
    adapter3.DrawBox(Vec3(0.0f, 0.0f, 0.0f), Vec3(0.5f, 0.5f, 0.5f),
                     Vec4(1.0f, 1.0f, 1.0f, 1.0f), true);
    adapter3.DrawLine(Vec3(-1.0f, 0.0f, 0.0f), Vec3(1.0f, 0.0f, 0.0f),
                      Vec4(1.0f, 0.0f, 0.0f, 1.0f));
    adapter2.DrawSegment(Vec2(-0.75f, -0.75f), Vec2(0.75f, -0.75f),
                         DebugColor(0.0f, 1.0f, 0.0f, 1.0f));
    ASSERT_GT(adapter3.BufferedSegmentCount(), 12u);
    ASSERT_GT(adapter2.BufferedSegmentCount(), 0u);

    fixture_.ClearBlack();
    Engine::Rendering::DebugDraw::View view{};
    view.viewProjection.Identity();
    ASSERT_EQ(service.BeginFrame(view, 0.016f), DebugStatus::Ok);
    adapter3.ReplayBuffered(service);
    adapter2.ReplayBuffered(service);
    EXPECT_EQ(adapter3.BufferedSegmentCount(), 0u);
    EXPECT_EQ(adapter2.BufferedSegmentCount(), 0u);
    ASSERT_EQ(service.EndFrame(), DebugStatus::Ok);
    fixture_.gl->Finish();

    std::vector<uint8_t> pixels(static_cast<size_t>(kSize) * kSize * 4, 0);
    fixture_.gl->BindFramebuffer(GL_FRAMEBUFFER, fixture_.fbo);
    fixture_.gl->ReadBuffer(GL_COLOR_ATTACHMENT0);
    fixture_.gl->ReadPixels(0, 0, kSize, kSize, GL_RGBA, GL_UNSIGNED_BYTE,
                            pixels.data());
    const auto at = [&](int x, int y) {
        const size_t i = (static_cast<size_t>(y) * kSize + x) * 4;
        return std::array<int, 4>{pixels[i], pixels[i + 1], pixels[i + 2], pixels[i + 3]};
    };
    int lit = 0;
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            const auto p = at(x, y);
            if (p[0] > 32 || p[1] > 32 || p[2] > 32) ++lit;
        }
    }
    EXPECT_GT(lit, 200) << "box edges + cross lines must rasterize, lit=" << lit;

    // Scan-based assertions: lines exactly on pixel boundaries
    // (y=0, y=-0.75) rasterize to either neighbouring row, so pin
    // counts/locations with tolerance instead of single pixels.
    int redDom = 0, greenDom = 0, whitePx = 0;
    int greenMinY = kSize, greenMaxY = -1;
    for (int y = 0; y < kSize; ++y) {
        for (int x = 0; x < kSize; ++x) {
            const auto p = at(x, y);
            if (p[0] > 200 && p[1] < 80) ++redDom;
            if (p[1] > 200 && p[0] < 80) {
                ++greenDom;
                greenMinY = (std::min)(greenMinY, y);
                greenMaxY = (std::max)(greenMaxY, y);
            }
            if (p[0] > 200 && p[1] > 200 && p[2] > 200) ++whitePx;
        }
    }
    EXPECT_GT(whitePx, 200) << "white box edges rasterized, white=" << whitePx;
    EXPECT_GE(redDom, 100) << "red cross line rasterized, redDom=" << redDom;
    EXPECT_GE(greenDom, 80) << "green 2D segment rasterized, greenDom=" << greenDom;
    EXPECT_GE(greenMinY, 14) << "green segment near NDC y=-0.75 row";
    EXPECT_LE(greenMaxY, 17) << "green segment near NDC y=-0.75 row";

    EXPECT_EQ(service.Shutdown(), DebugStatus::Ok);
}

TEST_F(GL46GraphicsTest, ScopeRendersIntoTextureAndRestoresBinding) {
    auto target = [&] {
        TextureDesc td;
        td.width = 8;
        td.height = 8;
        td.format = Format::RGBA8_UNorm;
        return fixture_.device->CreateTexture(td);
    }();
    TextureDesc depthDesc;
    depthDesc.width = 8;
    depthDesc.height = 8;
    depthDesc.format = Format::D32_Float;
    auto depth = fixture_.device->CreateTexture(depthDesc);
    ASSERT_NE(dynamic_cast<GL46Texture*>(target.get())->GetGLHandle(), 0u);

    auto pso = fixture_.device->CreateGraphicsPSO(ProbeDesc());
    ASSERT_NE(dynamic_cast<GL46PipelineState*>(pso.get())->program, 0u);

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    GLint beforeBinding = -1;
    fixture_.gl->GetIntegerv(GL_FRAMEBUFFER_BINDING, &beforeBinding);
    ASSERT_EQ(beforeBinding, static_cast<GLint>(fixture_.fbo));

    RenderTargetDesc desc{};
    desc.color[0] = target.get();
    desc.colorCount = 1;
    desc.depth = depth.get();
    desc.clearColor[0] = 1.0f;
    desc.clearColor[3] = 1.0f;
    cmd->BeginRendering(desc);
    GLint scopedBinding = -1;
    fixture_.gl->GetIntegerv(GL_FRAMEBUFFER_BINDING, &scopedBinding);
    EXPECT_NE(scopedBinding, 0);
    EXPECT_NE(scopedBinding, beforeBinding);

    // Nested BeginRendering is rejected: the scope stays the first.
    RenderTargetDesc nested{};
    nested.color[0] = target.get();
    nested.colorCount = 1;
    nested.clearColor[1] = 1.0f;
    nested.clearColor[3] = 1.0f;
    cmd->BeginRendering(nested);
    GLint afterNested = -1;
    fixture_.gl->GetIntegerv(GL_FRAMEBUFFER_BINDING, &afterNested);
    EXPECT_EQ(afterNested, scopedBinding);

    cmd->SetPipelineState(pso.get());
    cmd->Draw(3, 0);
    cmd->EndRendering();

    GLint restored = -1;
    fixture_.gl->GetIntegerv(GL_FRAMEBUFFER_BINDING, &restored);
    EXPECT_EQ(restored, beforeBinding);
    cmd->End();
    cmd->Submit(); // completion point: must be safe after End
    fixture_.gl->Finish();

    // Sample the scope target back through the texture probe.
    GraphicsPSODesc texDesc = GraphicsPSODesc::DefaultUI();
    texDesc.vertexShader = SID("gl46_tex_vs");
    texDesc.pixelShader = SID("gl46_tex_ps");
    texDesc.depthStencil.depthTest = false;
    texDesc.depthStencil.depthWrite = false;
    texDesc.rasterizer.cullMode = CullMode::None;
    auto texPso = fixture_.device->CreateGraphicsPSO(texDesc);
    ASSERT_NE(dynamic_cast<GL46PipelineState*>(texPso.get())->program, 0u);

    fixture_.ClearBlack();
    auto sample = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(sample, nullptr);
    sample->Begin();
    sample->BindNativeFramebuffer(fixture_.fbo);
    Viewport vp{};
    vp.x = 0.0f;
    vp.y = 0.0f;
    vp.width = static_cast<float>(kSize);
    vp.height = static_cast<float>(kSize);
    sample->SetViewport(vp);
    sample->SetPipelineState(texPso.get());
    sample->SetShaderResource(0, 0, target.get());
    sample->Draw(3, 0);
    sample->End();
    fixture_.gl->Finish();

    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_GT(px[0], 240) << "probe triangle R inside scope target, got " << (int)px[0];
    EXPECT_NEAR(px[1], 64, 10) << "probe triangle G, got " << (int)px[1];
    EXPECT_LT(px[2], 16) << "probe triangle B, got " << (int)px[2];
}

TEST_F(GL46GraphicsTest, ScopeClearFalsePreservesAndInvalidDescIsNoop) {
    TextureDesc td;
    td.width = 8;
    td.height = 8;
    td.format = Format::RGBA8_UNorm;
    auto target = fixture_.device->CreateTexture(td);
    ASSERT_NE(dynamic_cast<GL46Texture*>(target.get())->GetGLHandle(), 0u);

    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);

    RenderTargetDesc clearRed{};
    clearRed.color[0] = target.get();
    clearRed.colorCount = 1;
    clearRed.clearColor[0] = 1.0f;
    clearRed.clearColor[3] = 1.0f;
    cmd->BeginRendering(clearRed);
    cmd->EndRendering();

    // clear=false: the green clear color must be ignored (LOAD).
    RenderTargetDesc loadGreen{};
    loadGreen.color[0] = target.get();
    loadGreen.colorCount = 1;
    loadGreen.clear = false;
    loadGreen.clearColor[1] = 1.0f;
    loadGreen.clearColor[3] = 1.0f;
    cmd->BeginRendering(loadGreen);
    cmd->EndRendering();

    // Invalid desc (colorCount 0): no scope entered, binding unchanged.
    GLint bindingBefore = -1;
    fixture_.gl->GetIntegerv(GL_FRAMEBUFFER_BINDING, &bindingBefore);
    RenderTargetDesc invalid{};
    invalid.colorCount = 0;
    cmd->BeginRendering(invalid);
    GLint bindingAfter = -1;
    fixture_.gl->GetIntegerv(GL_FRAMEBUFFER_BINDING, &bindingAfter);
    EXPECT_EQ(bindingAfter, bindingBefore);
    cmd->EndRendering(); // no active scope: safe no-op
    cmd->End();
    cmd->Submit();
    fixture_.gl->Finish();

    GraphicsPSODesc texDesc = GraphicsPSODesc::DefaultUI();
    texDesc.vertexShader = SID("gl46_tex_vs");
    texDesc.pixelShader = SID("gl46_tex_ps");
    texDesc.depthStencil.depthTest = false;
    texDesc.depthStencil.depthWrite = false;
    texDesc.rasterizer.cullMode = CullMode::None;
    auto texPso = fixture_.device->CreateGraphicsPSO(texDesc);
    ASSERT_NE(dynamic_cast<GL46PipelineState*>(texPso.get())->program, 0u);

    fixture_.ClearBlack();
    auto sample = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(sample, nullptr);
    sample->Begin();
    sample->BindNativeFramebuffer(fixture_.fbo);
    Viewport vp{};
    vp.x = 0.0f;
    vp.y = 0.0f;
    vp.width = static_cast<float>(kSize);
    vp.height = static_cast<float>(kSize);
    sample->SetViewport(vp);
    sample->SetPipelineState(texPso.get());
    sample->SetShaderResource(0, 0, target.get());
    sample->Draw(3, 0);
    sample->End();
    fixture_.gl->Finish();

    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_GT(px[0], 240) << "red clear preserved across LOAD scope, R=" << (int)px[0];
    EXPECT_LT(px[1], 16) << "green clear color must be ignored, G=" << (int)px[1];
    EXPECT_LT(px[2], 16) << "B=" << (int)px[2];
}

TEST_F(GL46GraphicsTest, BlendStateAppliesAtDraw) {
    const auto makeUboPso = [&](bool blend) {
        GraphicsPSODesc desc = GraphicsPSODesc::DefaultUI();
        desc.vertexShader = SID("gl46_ubo_vs");
        desc.pixelShader = SID("gl46_ubo_ps");
        desc.blend.enable = blend; // SrcAlpha / InvSrcAlpha defaults
        desc.depthStencil.depthTest = false;
        desc.depthStencil.depthWrite = false;
        desc.rasterizer.cullMode = CullMode::None;
        auto pso = fixture_.device->CreateGraphicsPSO(desc);
        EXPECT_NE(dynamic_cast<GL46PipelineState*>(pso.get())->program, 0u);
        return pso;
    };
    auto opaquePso = makeUboPso(false);
    auto blendPso = makeUboPso(true);

    const auto makeColorBuffer = [&](float r, float g, float b, float a) {
        RHIBufferDesc bd;
        bd.size = 16;
        bd.memoryUsage = MemoryUsage::CPU_To_GPU;
        auto buffer = fixture_.device->CreateBuffer(bd);
        EXPECT_NE(buffer, nullptr);
        void* mapped = buffer ? buffer->GetMappedPtr() : nullptr;
        EXPECT_NE(mapped, nullptr);
        const float color[4] = {r, g, b, a};
        if (mapped) std::memcpy(mapped, color, sizeof(color));
        return buffer;
    };
    auto redBuf = makeColorBuffer(1.0f, 0.0f, 0.0f, 1.0f);
    auto greenHalfBuf = makeColorBuffer(0.0f, 1.0f, 0.0f, 0.5f);

    const auto drawWith = [&](IRHIPipelineState* pso, IRHIBuffer* buf) {
        auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
        EXPECT_NE(cmd, nullptr);
        cmd->Begin();
        cmd->BindNativeFramebuffer(fixture_.fbo);
        cmd->SetPipelineState(pso);
        cmd->SetConstantBuffer(0, 0, buf, 0, 16);
        cmd->Draw(3, 0);
        cmd->End();
        fixture_.gl->Finish();
        return fixture_.ReadCenter();
    };

    fixture_.ClearBlack();
    std::vector<uint8_t> px = drawWith(opaquePso.get(), redBuf.get());
    EXPECT_GT(px[0], 250) << "opaque red R=" << (int)px[0];
    EXPECT_LT(px[1], 8) << "opaque red G=" << (int)px[1];

    // SrcAlpha/InvSrcAlpha: 0.5*green + 0.5*red.
    px = drawWith(blendPso.get(), greenHalfBuf.get());
    EXPECT_NEAR(px[0], 128, 4) << "blended R=" << (int)px[0];
    EXPECT_NEAR(px[1], 128, 4) << "blended G=" << (int)px[1];
    EXPECT_LT(px[2], 8) << "blended B=" << (int)px[2];

    // Blend disabled again: fragment replaces, alpha written as-is.
    px = drawWith(opaquePso.get(), greenHalfBuf.get());
    EXPECT_LT(px[0], 8) << "overwrite R=" << (int)px[0];
    EXPECT_GT(px[1], 250) << "overwrite G=" << (int)px[1];
    EXPECT_NEAR(px[3], 128, 4) << "overwrite A=" << (int)px[3];
}

TEST_F(GL46GraphicsTest, DepthStateAppliesAtDraw) {
    TextureDesc colorDesc;
    colorDesc.width = 8;
    colorDesc.height = 8;
    colorDesc.format = Format::RGBA8_UNorm;
    auto target = fixture_.device->CreateTexture(colorDesc);
    TextureDesc depthDesc = colorDesc;
    depthDesc.format = Format::D32_Float;
    auto depth = fixture_.device->CreateTexture(depthDesc);
    ASSERT_NE(dynamic_cast<GL46Texture*>(target.get())->GetGLHandle(), 0u);
    ASSERT_NE(dynamic_cast<GL46Texture*>(depth.get())->GetGLHandle(), 0u);

    const auto makeColorBuffer = [&](float r, float g, float b, float a) {
        RHIBufferDesc bd;
        bd.size = 16;
        bd.memoryUsage = MemoryUsage::CPU_To_GPU;
        auto buffer = fixture_.device->CreateBuffer(bd);
        EXPECT_NE(buffer, nullptr);
        void* mapped = buffer ? buffer->GetMappedPtr() : nullptr;
        EXPECT_NE(mapped, nullptr);
        const float color[4] = {r, g, b, a};
        if (mapped) std::memcpy(mapped, color, sizeof(color));
        return buffer;
    };
    auto blueBuf = makeColorBuffer(0.0f, 0.0f, 1.0f, 1.0f);
    auto greenBuf = makeColorBuffer(0.0f, 1.0f, 0.0f, 1.0f);
    auto redBuf = makeColorBuffer(1.0f, 0.0f, 0.0f, 1.0f);

    const auto makeDepthPso = [&](CompareFunc func) {
        GraphicsPSODesc desc = GraphicsPSODesc::DefaultUI();
        desc.vertexShader = SID("gl46_ubo_vs");
        desc.pixelShader = SID("gl46_ubo_ps");
        desc.blend.enable = false;
        desc.depthStencil.depthTest = true;
        desc.depthStencil.depthWrite = true;
        desc.depthStencil.depthFunc = func;
        desc.rasterizer.cullMode = CullMode::None;
        auto pso = fixture_.device->CreateGraphicsPSO(desc);
        EXPECT_NE(dynamic_cast<GL46PipelineState*>(pso.get())->program, 0u);
        return pso;
    };
    auto psoLessEqual = makeDepthPso(CompareFunc::LessEqual);
    auto psoLess = makeDepthPso(CompareFunc::Less);
    auto psoAlways = makeDepthPso(CompareFunc::Always);

    GraphicsPSODesc texDesc = GraphicsPSODesc::DefaultUI();
    texDesc.vertexShader = SID("gl46_tex_vs");
    texDesc.pixelShader = SID("gl46_tex_ps");
    texDesc.depthStencil.depthTest = false;
    texDesc.depthStencil.depthWrite = false;
    texDesc.rasterizer.cullMode = CullMode::None;
    auto texPso = fixture_.device->CreateGraphicsPSO(texDesc);
    ASSERT_NE(dynamic_cast<GL46PipelineState*>(texPso.get())->program, 0u);

    const auto drawScope = [&](bool clear, IRHIPipelineState* pso, IRHIBuffer* buf) {
        auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
        EXPECT_NE(cmd, nullptr);
        cmd->Begin();
        RenderTargetDesc desc{};
        desc.color[0] = target.get();
        desc.colorCount = 1;
        desc.depth = depth.get();
        desc.clear = clear;
        desc.clearColor[3] = 1.0f;
        cmd->BeginRendering(desc);
        cmd->SetPipelineState(pso);
        cmd->SetConstantBuffer(0, 0, buf, 0, 16);
        cmd->Draw(3, 0);
        cmd->EndRendering();
        cmd->End();
        fixture_.gl->Finish();
    };
    const auto sampleCenter = [&] {
        fixture_.ClearBlack();
        auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
        EXPECT_NE(cmd, nullptr);
        cmd->Begin();
        cmd->BindNativeFramebuffer(fixture_.fbo);
        Viewport vp{};
        vp.x = 0.0f;
        vp.y = 0.0f;
        vp.width = static_cast<float>(kSize);
        vp.height = static_cast<float>(kSize);
        cmd->SetViewport(vp);
        cmd->SetPipelineState(texPso.get());
        cmd->SetShaderResource(0, 0, target.get());
        cmd->Draw(3, 0);
        cmd->End();
        fixture_.gl->Finish();
        return fixture_.ReadCenter();
    };

    // A: blue at depth 0.5 vs cleared 1.0 (LessEqual) -> shaded.
    drawScope(true, psoLessEqual.get(), blueBuf.get());
    std::vector<uint8_t> px = sampleCenter();
    EXPECT_GT(px[2], 240) << "A blue B=" << (int)px[2];
    EXPECT_LT(px[0], 16) << "A blue R=" << (int)px[0];

    // B: green at equal depth with strict Less -> rejected, stays blue.
    drawScope(false, psoLess.get(), greenBuf.get());
    px = sampleCenter();
    EXPECT_GT(px[2], 240) << "B still blue B=" << (int)px[2];
    EXPECT_LT(px[1], 16) << "B green rejected G=" << (int)px[1];

    // C: green with LessEqual at equal depth -> passes.
    drawScope(false, psoLessEqual.get(), greenBuf.get());
    px = sampleCenter();
    EXPECT_GT(px[1], 240) << "C green G=" << (int)px[1];
    EXPECT_LT(px[2], 16) << "C green B=" << (int)px[2];

    // D: red with Always overwrites regardless of depth.
    drawScope(false, psoAlways.get(), redBuf.get());
    px = sampleCenter();
    EXPECT_GT(px[0], 240) << "D red R=" << (int)px[0];
    EXPECT_LT(px[1], 16) << "D red G=" << (int)px[1];
}

TEST_F(GL46GraphicsTest, SwapChainBackBuffersRenderPresentResize) {
    SwapChainDesc desc;
    desc.width = 8;
    desc.height = 8;
    desc.format = Format::RGBA8_UNorm;
    desc.bufferCount = 2;
    auto swapChain = fixture_.device->CreateSwapChain(desc);
    ASSERT_NE(swapChain, nullptr);
    EXPECT_EQ(swapChain->GetBufferCount(), 2u);
    EXPECT_EQ(swapChain->GetCurrentBackBufferIndex(), 0u);
    IRHITexture* bb0 = swapChain->GetBackBuffer(0);
    IRHITexture* bb1 = swapChain->GetBackBuffer(1);
    ASSERT_NE(bb0, nullptr);
    ASSERT_NE(bb1, nullptr);
    EXPECT_NE(bb0, bb1);
    EXPECT_EQ(bb0->GetWidth(), 8u);
    EXPECT_EQ(bb0->GetHeight(), 8u);
    EXPECT_EQ(swapChain->GetBackBuffer(2), nullptr);
    ASSERT_NE(dynamic_cast<GL46Texture*>(bb0)->GetGLHandle(), 0u);

    // Render the probe triangle into backbuffer 0 through a scope.
    auto pso = fixture_.device->CreateGraphicsPSO(ProbeDesc());
    ASSERT_NE(dynamic_cast<GL46PipelineState*>(pso.get())->program, 0u);
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    RenderTargetDesc scope{};
    scope.color[0] = bb0;
    scope.colorCount = 1;
    scope.clearColor[3] = 1.0f;
    cmd->BeginRendering(scope);
    cmd->SetPipelineState(pso.get());
    cmd->Draw(3, 0);
    cmd->EndRendering();
    cmd->End();
    fixture_.gl->Finish();

    swapChain->Present();
    EXPECT_EQ(swapChain->GetCurrentBackBufferIndex(), 1u);
    swapChain->Present();
    EXPECT_EQ(swapChain->GetCurrentBackBufferIndex(), 0u);

    // Sample backbuffer 0 back through the texture probe.
    GraphicsPSODesc texDesc = GraphicsPSODesc::DefaultUI();
    texDesc.vertexShader = SID("gl46_tex_vs");
    texDesc.pixelShader = SID("gl46_tex_ps");
    texDesc.depthStencil.depthTest = false;
    texDesc.depthStencil.depthWrite = false;
    texDesc.rasterizer.cullMode = CullMode::None;
    auto texPso = fixture_.device->CreateGraphicsPSO(texDesc);
    ASSERT_NE(dynamic_cast<GL46PipelineState*>(texPso.get())->program, 0u);

    fixture_.ClearBlack();
    auto sample = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(sample, nullptr);
    sample->Begin();
    sample->BindNativeFramebuffer(fixture_.fbo);
    Viewport vp{};
    vp.x = 0.0f;
    vp.y = 0.0f;
    vp.width = static_cast<float>(kSize);
    vp.height = static_cast<float>(kSize);
    sample->SetViewport(vp);
    sample->SetPipelineState(texPso.get());
    sample->SetShaderResource(0, 0, bb0);
    sample->Draw(3, 0);
    sample->End();
    fixture_.gl->Finish();

    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_GT(px[0], 240) << "probe in backbuffer R=" << (int)px[0];
    EXPECT_NEAR(px[1], 64, 10) << "probe in backbuffer G=" << (int)px[1];

    swapChain->Resize(16, 16);
    EXPECT_EQ(swapChain->GetBufferCount(), 2u);
    ASSERT_NE(swapChain->GetBackBuffer(0), nullptr);
    EXPECT_EQ(swapChain->GetBackBuffer(0)->GetWidth(), 16u);
    EXPECT_EQ(swapChain->GetBackBuffer(0)->GetHeight(), 16u);
    swapChain->Resize(0, 0); // ignored
    EXPECT_EQ(swapChain->GetBackBuffer(0)->GetWidth(), 16u);
    swapChain->Present(); // safe after resize
}

TEST_F(GL46GraphicsTest, TextureFormatsAllocateAndBgraSwizzles) {
    // Every uncompressed format with a GL equivalent must allocate
    // (handle != 0); BCn formats stay unmapped by design.
    const Format formats[] = {
        Format::R8_UNorm, Format::R8_SNorm, Format::R8_UInt, Format::R8_SInt,
        Format::R16_UNorm, Format::R16_SNorm, Format::R16_UInt, Format::R16_SInt,
        Format::R16_Float,
        Format::RG8_UNorm, Format::RG8_SNorm, Format::RG8_UInt, Format::RG8_SInt,
        Format::R32_UInt, Format::R32_SInt, Format::R32_Float,
        Format::RG16_UNorm, Format::RG16_SNorm, Format::RG16_UInt, Format::RG16_SInt,
        Format::RG16_Float,
        Format::RGBA8_UNorm, Format::RGBA8_SNorm, Format::RGBA8_UInt, Format::RGBA8_SInt,
        Format::RGBA8_sRGB, Format::BGRA8_UNorm, Format::BGRA8_sRGB,
        Format::RG32_UInt, Format::RG32_SInt, Format::RG32_Float,
        Format::RGB32_UInt, Format::RGB32_SInt, Format::RGB32_Float,
        Format::RGBA16_UNorm, Format::RGBA16_SNorm, Format::RGBA16_UInt,
        Format::RGBA16_SInt, Format::RGBA16_Float,
        Format::RGBA32_UInt, Format::RGBA32_SInt, Format::RGBA32_Float,
        Format::D16_UNorm, Format::D24_UNorm_S8_UInt, Format::D32_Float,
        Format::D32_Float_S8_UInt,
    };
    for (Format fmt : formats) {
        TextureDesc td;
        td.width = 4;
        td.height = 4;
        td.format = fmt;
        auto tex = fixture_.device->CreateTexture(td);
        ASSERT_NE(tex, nullptr) << "format " << static_cast<int>(fmt);
        EXPECT_NE(dynamic_cast<GL46Texture*>(tex.get())->GetGLHandle(), 0u)
            << "format " << static_cast<int>(fmt) << " must allocate";
    }
    EXPECT_EQ(fixture_.gl->GetError(), GL_NO_ERROR);

    // BGRA8_UNorm: memory order B,G,R,A must sample back as R,G,B.
    uint8_t bgra[4 * 4 * 4];
    for (int i = 0; i < 16; ++i) {
        bgra[i * 4 + 0] = 10;  // B
        bgra[i * 4 + 1] = 20;  // G
        bgra[i * 4 + 2] = 30;  // R
        bgra[i * 4 + 3] = 255; // A
    }
    TextureDesc td;
    td.width = 4;
    td.height = 4;
    td.format = Format::BGRA8_UNorm;
    td.initialData = bgra;
    auto bgraTex = fixture_.device->CreateTexture(td);
    ASSERT_NE(dynamic_cast<GL46Texture*>(bgraTex.get())->GetGLHandle(), 0u);

    GraphicsPSODesc texDesc = GraphicsPSODesc::DefaultUI();
    texDesc.vertexShader = SID("gl46_tex_vs");
    texDesc.pixelShader = SID("gl46_tex_ps");
    texDesc.depthStencil.depthTest = false;
    texDesc.depthStencil.depthWrite = false;
    texDesc.rasterizer.cullMode = CullMode::None;
    auto texPso = fixture_.device->CreateGraphicsPSO(texDesc);
    ASSERT_NE(dynamic_cast<GL46PipelineState*>(texPso.get())->program, 0u);

    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetPipelineState(texPso.get());
    cmd->SetShaderResource(0, 0, bgraTex.get());
    cmd->Draw(3, 0);
    cmd->End();
    fixture_.gl->Finish();

    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_NEAR(px[0], 30, 2) << "swizzled R=" << (int)px[0];
    EXPECT_NEAR(px[1], 20, 2) << "G=" << (int)px[1];
    EXPECT_NEAR(px[2], 10, 2) << "swizzled B=" << (int)px[2];
}

TEST_F(GL46GraphicsTest, StencilMaskRestrictsDraw) {
    // 9.284: stencil func/ref now reach GL. Pass 1 writes stencil=1
    // inside a scissor rect (Always/Replace); pass 2 draws everywhere
    // with Equal(1) and must only land where the mask wrote.
    TextureDesc colorDesc;
    colorDesc.width = 8;
    colorDesc.height = 8;
    colorDesc.format = Format::RGBA8_UNorm;
    auto color = fixture_.device->CreateTexture(colorDesc);
    TextureDesc depthDesc = colorDesc;
    depthDesc.format = Format::D24_UNorm_S8_UInt; // packed depth-stencil
    auto depth = fixture_.device->CreateTexture(depthDesc);
    ASSERT_NE(dynamic_cast<GL46Texture*>(color.get())->GetGLHandle(), 0u);
    ASSERT_NE(dynamic_cast<GL46Texture*>(depth.get())->GetGLHandle(), 0u);

    const auto makeColorBuffer = [&](float r, float g, float b) {
        RHIBufferDesc bd;
        bd.size = 16;
        bd.memoryUsage = MemoryUsage::CPU_To_GPU;
        auto buffer = fixture_.device->CreateBuffer(bd);
        EXPECT_NE(buffer, nullptr);
        void* mapped = buffer ? buffer->GetMappedPtr() : nullptr;
        EXPECT_NE(mapped, nullptr);
        const float rgba[4] = {r, g, b, 1.0f};
        if (mapped) std::memcpy(mapped, rgba, sizeof(rgba));
        return buffer;
    };
    auto blueBuf = makeColorBuffer(0.0f, 0.0f, 1.0f);
    auto greenBuf = makeColorBuffer(0.0f, 1.0f, 0.0f);

    const auto makePso = [&](CompareFunc func, uint8_t ref, StencilOp op) {
        GraphicsPSODesc desc = GraphicsPSODesc::DefaultUI();
        desc.vertexShader = SID("gl46_ubo_vs");
        desc.pixelShader = SID("gl46_ubo_ps");
        desc.blend.enable = false;
        desc.depthStencil.depthTest = false;
        desc.depthStencil.depthWrite = false;
        desc.depthStencil.stencilTest = true;
        desc.depthStencil.stencilFunc = func;
        desc.depthStencil.stencilRef = ref;
        desc.depthStencil.frontOp = op;
        desc.depthStencil.backOp = op;
        desc.rasterizer.cullMode = CullMode::None;
        auto pso = fixture_.device->CreateGraphicsPSO(desc);
        EXPECT_NE(dynamic_cast<GL46PipelineState*>(pso.get())->program, 0u);
        return pso;
    };
    auto maskPso = makePso(CompareFunc::Always, 1, StencilOp::Replace);
    auto testPso = makePso(CompareFunc::Equal, 1, StencilOp::Keep);

    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    RenderTargetDesc scope{};
    scope.color[0] = color.get();
    scope.colorCount = 1;
    scope.depth = depth.get();
    scope.clear = true;
    scope.clearColor[3] = 1.0f;
    cmd->BeginRendering(scope);
    // Pass 1: stencil=1 only in the left half (scissor after PSO state,
    // since SetPipelineState re-applies the PSO's scissor setting).
    cmd->SetPipelineState(maskPso.get());
    cmd->SetConstantBuffer(0, 0, blueBuf.get(), 0, 16);
    cmd->SetScissorRect(Rect{0, 0, 4, 8}); // half of the 8x8 scope target
    cmd->Draw(3, 0);
    // Pass 2: Equal(1) everywhere; scissor off via the PSO's own state.
    cmd->SetPipelineState(testPso.get());
    cmd->SetConstantBuffer(0, 0, greenBuf.get(), 0, 16);
    cmd->Draw(3, 0);
    cmd->EndRendering();
    cmd->End();
    cmd->Submit();
    fixture_.gl->Finish();
    EXPECT_EQ(fixture_.gl->GetError(), GL_NO_ERROR);

    // Sample both halves of the scope target through the texture probe.
    GraphicsPSODesc texDesc = GraphicsPSODesc::DefaultUI();
    texDesc.vertexShader = SID("gl46_tex_vs");
    texDesc.pixelShader = SID("gl46_tex_ps");
    texDesc.depthStencil.depthTest = false;
    texDesc.depthStencil.depthWrite = false;
    texDesc.rasterizer.cullMode = CullMode::None;
    auto texPso = fixture_.device->CreateGraphicsPSO(texDesc);
    ASSERT_NE(dynamic_cast<GL46PipelineState*>(texPso.get())->program, 0u);

    const auto sampleAt = [&](int x, int y) {
        fixture_.ClearBlack();
        auto sample = fixture_.device->CreateCommandList(CommandListType::Direct);
        EXPECT_NE(sample, nullptr);
        sample->Begin();
        sample->BindNativeFramebuffer(fixture_.fbo);
        Viewport vp{};
        vp.x = 0.0f;
        vp.y = 0.0f;
        vp.width = static_cast<float>(kSize);
        vp.height = static_cast<float>(kSize);
        sample->SetViewport(vp);
        sample->SetPipelineState(texPso.get());
        sample->SetShaderResource(0, 0, color.get());
        sample->Draw(3, 0);
        sample->End();
        fixture_.gl->Finish();
        return fixture_.ReadPixel(x, y);
    };

    const std::vector<uint8_t> left = sampleAt(kSize / 4, kSize / 2);
    EXPECT_LT(left[0], 16) << "left R=" << (int)left[0];
    EXPECT_GT(left[1], 240) << "left half passes the stencil test, G=" << (int)left[1];
    EXPECT_LT(left[2], 16) << "left B=" << (int)left[2];

    const std::vector<uint8_t> right = sampleAt(kSize * 3 / 4, kSize / 2);
    EXPECT_LT(right[0], 16) << "right R=" << (int)right[0];
    EXPECT_LT(right[1], 16) << "right half fails Equal(1), G=" << (int)right[1];
    EXPECT_LT(right[2], 16) << "right B=" << (int)right[2];
}

TEST_F(GL46GraphicsTest, MultisampleTextureRendersAndResolves) {
    TextureDesc msaaDesc;
    msaaDesc.width = 8;
    msaaDesc.height = 8;
    msaaDesc.format = Format::RGBA8_UNorm;
    msaaDesc.sampleCount = 4;
    auto msaa = fixture_.device->CreateTexture(msaaDesc);
    auto* glMsaa = dynamic_cast<GL46Texture*>(msaa.get());
    ASSERT_NE(glMsaa, nullptr);
    ASSERT_NE(glMsaa->GetGLHandle(), 0u) << "multisample texture must allocate";
    EXPECT_EQ(glMsaa->GetTarget(), GL_TEXTURE_2D_MULTISAMPLE);

    TextureDesc resolvedDesc;
    resolvedDesc.width = 8;
    resolvedDesc.height = 8;
    resolvedDesc.format = Format::RGBA8_UNorm;
    auto resolved = fixture_.device->CreateTexture(resolvedDesc);
    ASSERT_NE(dynamic_cast<GL46Texture*>(resolved.get())->GetGLHandle(), 0u);

    auto pso = fixture_.device->CreateGraphicsPSO(ProbeDesc());
    ASSERT_NE(dynamic_cast<GL46PipelineState*>(pso.get())->program, 0u);

    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    RenderTargetDesc scope{};
    scope.color[0] = msaa.get();
    scope.colorCount = 1;
    scope.clearColor[3] = 1.0f;
    cmd->BeginRendering(scope);
    cmd->SetPipelineState(pso.get());
    cmd->Draw(3, 0);
    cmd->EndRendering();
    cmd->ResolveTexture(msaa.get(), resolved.get());
    cmd->End();
    cmd->Submit();
    fixture_.gl->Finish();
    EXPECT_EQ(fixture_.gl->GetError(), GL_NO_ERROR);

    // Sample the resolved texture through the texture probe.
    GraphicsPSODesc texDesc = GraphicsPSODesc::DefaultUI();
    texDesc.vertexShader = SID("gl46_tex_vs");
    texDesc.pixelShader = SID("gl46_tex_ps");
    texDesc.depthStencil.depthTest = false;
    texDesc.depthStencil.depthWrite = false;
    texDesc.rasterizer.cullMode = CullMode::None;
    auto texPso = fixture_.device->CreateGraphicsPSO(texDesc);
    ASSERT_NE(dynamic_cast<GL46PipelineState*>(texPso.get())->program, 0u);

    fixture_.ClearBlack();
    auto sample = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(sample, nullptr);
    sample->Begin();
    sample->BindNativeFramebuffer(fixture_.fbo);
    Viewport vp{};
    vp.x = 0.0f;
    vp.y = 0.0f;
    vp.width = static_cast<float>(kSize);
    vp.height = static_cast<float>(kSize);
    sample->SetViewport(vp);
    sample->SetPipelineState(texPso.get());
    sample->SetShaderResource(0, 0, resolved.get());
    sample->Draw(3, 0);
    sample->End();
    fixture_.gl->Finish();

    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_GT(px[0], 250) << "resolved probe R=" << (int)px[0];
    EXPECT_NEAR(px[1], 64, 6) << "resolved probe G=" << (int)px[1];
    EXPECT_LT(px[2], 12) << "resolved probe B=" << (int)px[2];
}

TEST(GL46GraphicsStub, TextureRecordsDimsWithoutAllocation) {
    GL46Device stub;
    TextureDesc td;
    td.width = 4;
    td.height = 8;
    td.format = Format::RGBA8_UNorm;
    auto texture = stub.CreateTexture(td);
    ASSERT_NE(texture, nullptr);
    EXPECT_EQ(texture->GetWidth(), 4u);
    EXPECT_EQ(texture->GetHeight(), 8u);
    EXPECT_EQ(texture->GetFormat(), Format::RGBA8_UNorm);
    auto* glTex = dynamic_cast<GL46Texture*>(texture.get());
    ASSERT_NE(glTex, nullptr);
    EXPECT_EQ(glTex->GetGLHandle(), 0u);
}

TEST(GL46GraphicsStub, UninitializedDeviceIsSafe) {
    GL46Device stub;
    auto pso = stub.CreateGraphicsPSO(ProbeDesc());
    ASSERT_NE(pso, nullptr);
    auto* glPso = dynamic_cast<GL46PipelineState*>(pso.get());
    ASSERT_NE(glPso, nullptr);
    EXPECT_EQ(glPso->program, 0u);

    // Queue completion on a stub device must be a safe no-op.
    auto* queue = stub.GetQueue(QueueType::Graphics);
    ASSERT_NE(queue, nullptr);
    EXPECT_EQ(queue->GetType(), QueueType::Graphics);
    queue->WaitIdle();
    stub.WaitIdle();

    // Swapchain on a stub device: recorded dims, safe Present/Resize.
    SwapChainDesc scDesc;
    scDesc.width = 4;
    scDesc.height = 4;
    scDesc.bufferCount = 2;
    auto swapChain = stub.CreateSwapChain(scDesc);
    ASSERT_NE(swapChain, nullptr);
    EXPECT_EQ(swapChain->GetBufferCount(), 2u);
    ASSERT_NE(swapChain->GetBackBuffer(0), nullptr);
    EXPECT_EQ(swapChain->GetBackBuffer(0)->GetWidth(), 4u);
    swapChain->Present();
    swapChain->Resize(8, 8);
    EXPECT_EQ(swapChain->GetBackBuffer(0)->GetWidth(), 8u);
}

TEST_F(GL46GraphicsTest, QueueWaitIdleCompletesPendingWork) {
    auto* queue = fixture_.device->GetQueue(QueueType::Graphics);
    ASSERT_NE(queue, nullptr);
    EXPECT_EQ(queue->GetType(), QueueType::Graphics);

    auto pso = fixture_.device->CreateGraphicsPSO(ProbeDesc());
    ASSERT_NE(dynamic_cast<GL46PipelineState*>(pso.get())->program, 0u);
    fixture_.ClearBlack();
    auto cmd = fixture_.device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->BindNativeFramebuffer(fixture_.fbo);
    cmd->SetPipelineState(pso.get());
    cmd->Draw(3, 0);
    cmd->End();

    queue->WaitIdle(); // drains: the draw must be visible without Finish
    const std::vector<uint8_t> px = fixture_.ReadCenter();
    EXPECT_GT(px[0], 250) << "probe draw visible after queue WaitIdle, R=" << (int)px[0];
    EXPECT_EQ(fixture_.gl->GetError(), GL_NO_ERROR);
}

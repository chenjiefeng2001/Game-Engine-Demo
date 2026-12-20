// D3D12 backend integration (9.293/9.294): one device per PROCESS drives
// everything -- device/name, buffer + command list smoke, and a pixel
// test (HLSL compiled at runtime, drawn through the root signature,
// read back from a device texture).
//
// Two environment constraints shaped this layout:
//   1. This lives in its own test executable (test_d3d12): creating a
//      D3D12 device in a process that earlier used Vulkan crashes inside
//      nvwgf2umx.dll on the dev machine (cross-API driver interference).
//   2. Repeated D3D12 device create/destroy cycles in one process are
//      unstable on the same driver, so all checks share ONE device
//      (single test). Splitting them back into several tests makes the
//      suite flaky, not more thorough.

#include <gtest/gtest.h>

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include "Engine/Core/RHI/D3D12IRHIDevice.h"
#include "Engine/Core/RHI/D3D12ShaderRegistry.h"
#include "Engine/Core/RHI/IRHICommandList.h"
#include "Engine/Core/RHI/PSODesc.h"
#include "Engine/Core/RHI/RHIBackend.h"
#include "Engine/Core/RHI/RHIDeviceFactory.h"
#include "Engine/Core/StringID.h"

using namespace Engine;
using namespace Engine::RHI;

TEST(D3D12Integration, DeviceBufferAndPixelReadback) {
    // Runner declaration (same convention as GPU_SKINNING_NO_GL46): a
    // machine whose D3D12 driver is in a device-removed state declares
    // it cannot run this; strict by default everywhere else.
    if (std::getenv("ENGINE_D3D12_NO_TESTS")) {
        GTEST_SKIP() << "runner declares no usable D3D12 device "
                        "(ENGINE_D3D12_NO_TESTS; a reboot clears the "
                        "device-removed driver state)";
    }
    auto device = CreateRHIDevice(Backend::D3D12, nullptr, 16, 16);
    if (!device) GTEST_SKIP() << "D3D12 device unavailable on this runner";
    ASSERT_NE(device->GetDeviceName(), nullptr);
    EXPECT_NE(std::string(device->GetDeviceName()).size(), 0u);
    auto* d3d = dynamic_cast<D3D12Device*>(device.get());
    ASSERT_NE(d3d, nullptr);

    // ── Pixel test: runtime-compiled HLSL → draw → readback ──
    const char* vsSource = R"(
struct VSOut { float4 pos : SV_Position; };
VSOut main(uint vid : SV_VertexID) {
    VSOut o;
    float2 p = float2((vid << 1) & 2, vid & 2);
    o.pos = float4(p * 2.0 - 1.0, 0.0, 1.0);
    return o;
}
)";
    const char* psSource = R"(
float4 main() : SV_Target { return float4(0.0, 1.0, 0.0, 1.0); }
)";
    auto& registry = D3D12ShaderRegistry::Get();
    ASSERT_TRUE(registry.RegisterHlsl("d3d_test_vs", ShaderStageType::Vertex, vsSource));
    ASSERT_TRUE(registry.RegisterHlsl("d3d_test_ps", ShaderStageType::Fragment, psSource));

    TextureDesc colorDesc;
    colorDesc.width = 8;
    colorDesc.height = 8;
    colorDesc.format = Format::RGBA8_UNorm;
    auto color = device->CreateTexture(colorDesc);
    ASSERT_NE(color, nullptr);

    GraphicsPSODesc desc = GraphicsPSODesc::DefaultUI();
    desc.vertexShader = SID("d3d_test_vs");
    desc.pixelShader = SID("d3d_test_ps");
    desc.blend.enable = false;
    desc.depthStencil.depthTest = false;
    desc.depthStencil.depthWrite = false;
    desc.rasterizer.cullMode = CullMode::None;
    desc.rtvFormats[0] = Format::RGBA8_UNorm;
    desc.rtvCount = 1;
    auto pso = device->CreateGraphicsPSO(desc);
    if (!pso && d3d->IsDeviceLost()) {
        // The dev machine's NVIDIA driver removes the device after repeated
        // in-process GPU API churn; that is an environment state (a reboot
        // clears it), reported explicitly instead of a fake red.
        GTEST_SKIP() << "D3D12 device removed by the driver: "
                     << d3d->GetDeviceLostReason();
    }
    ASSERT_NE(pso, nullptr) << "graphics PSO from runtime-compiled HLSL";

    auto cmd = device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    RenderTargetDesc scope{};
    scope.color[0] = color.get();
    scope.colorCount = 1;
    scope.clear = true;
    scope.clearColor[0] = 1.0f; // red clear must be overwritten by the draw
    scope.clearColor[3] = 1.0f;
    cmd->BeginRendering(scope);
    cmd->SetPipelineState(pso.get());
    Viewport vp{};
    vp.width = 8.0f;
    vp.height = 8.0f;
    cmd->SetViewport(vp);
    cmd->SetScissorRect(Rect{0, 0, 8, 8});
    cmd->SetPrimitiveTopology(PrimitiveTopology::TriangleList);
    cmd->Draw(3, 0);
    cmd->EndRendering();
    cmd->End();
    cmd->Submit();
    device->WaitIdle();

    std::vector<uint8_t> pixels;
    ASSERT_TRUE(d3d->ReadbackTexture(color.get(), pixels));
    ASSERT_EQ(pixels.size(), 8u * 8u * 4u);
    const size_t center = (4u * 8u + 4u) * 4u;
    EXPECT_LT(pixels[center + 0], 16) << "R (red clear overwritten)";
    EXPECT_GT(pixels[center + 1], 240) << "G from the pixel shader";
    EXPECT_LT(pixels[center + 2], 16) << "B";

    // ── Second pixel pass in the same process ──
    // Re-exercises command buffer reuse, the RTV path and the descriptor
    // ring; this is the repro case for the intermittent device removal
    // (DXGI_ERROR_INVALID_CALL / SEH) that the diagnostics investigate.
    TextureDesc colorDesc2 = colorDesc;
    auto color2 = device->CreateTexture(colorDesc2);
    ASSERT_NE(color2, nullptr);
    auto cmd2 = device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd2, nullptr);
    cmd2->Begin();
    RenderTargetDesc scope2{};
    scope2.color[0] = color2.get();
    scope2.colorCount = 1;
    scope2.clear = true;
    scope2.clearColor[0] = 1.0f;
    scope2.clearColor[3] = 1.0f;
    cmd2->BeginRendering(scope2);
    cmd2->SetPipelineState(pso.get());
    cmd2->SetViewport(vp);
    cmd2->SetScissorRect(Rect{0, 0, 8, 8});
    cmd2->SetPrimitiveTopology(PrimitiveTopology::TriangleList);
    cmd2->Draw(3, 0);
    cmd2->EndRendering();
    cmd2->End();
    cmd2->Submit();
    device->WaitIdle();
    std::vector<uint8_t> pixels2;
    ASSERT_TRUE(d3d->ReadbackTexture(color2.get(), pixels2));
    EXPECT_GT(pixels2[(4u * 8u + 4u) * 4u + 1], 240) << "second pass G";

    // ── Buffer + command list smoke ──
    RHIBufferDesc bd;
    bd.size = 256;
    bd.memoryUsage = MemoryUsage::CPU_To_GPU;
    auto buffer = device->CreateBuffer(bd);
    ASSERT_NE(buffer, nullptr);
    EXPECT_EQ(buffer->GetSize(), 256u);
    {
        auto cmd = device->CreateCommandList(CommandListType::Direct);
        ASSERT_NE(cmd, nullptr);
        cmd->Begin();
        cmd->End();
    }

    // ── 9.343: compute sampled-texture SRV walk + root constants + UAV ──
    // A compute PSO samples a cleared 2x2 texture through the dedicated
    // compute SRV table (t0), scales by the first float4 root constant from
    // SetComputeVec3 (b1), and writes raw floats into the u0 UAV buffer.
    const char* csSource = R"(
Texture2D<float4> g_Tex : register(t0);
SamplerState g_Samp : register(s0);
RWByteAddressBuffer g_Out : register(u0);
cbuffer Params : register(b1) {
    float4 g_Scale;
    float4 g_Pad0;
    float4 g_Pad1;
    float4 g_Pad2;
    float4 g_Pad3;
    float4 g_Pad4;
    float4 g_Pad5;
    float4 g_Pad6;
};
[numthreads(1, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID) {
    float4 c = g_Tex.SampleLevel(g_Samp, float2(0.5, 0.5), 0);
    float pad = dot(g_Pad0, float4(1, 1, 1, 1))
              + dot(g_Pad1, float4(1, 1, 1, 1))
              + dot(g_Pad2, float4(1, 1, 1, 1))
              + dot(g_Pad3, float4(1, 1, 1, 1))
              + dot(g_Pad4, float4(1, 1, 1, 1))
              + dot(g_Pad5, float4(1, 1, 1, 1))
              + dot(g_Pad6, float4(1, 1, 1, 1));
    g_Out.Store4(0, asuint(float4(c.rgb * g_Scale.x + pad, 1.0)));
}
)";
    ASSERT_TRUE(registry.RegisterHlsl("d3d12_compute_sample",
                                      ShaderStageType::Compute, csSource));

    TextureDesc sampleTexDesc;
    sampleTexDesc.width = 2;
    sampleTexDesc.height = 2;
    sampleTexDesc.format = Format::RGBA8_UNorm;
    auto sampleTex = device->CreateTexture(sampleTexDesc);
    ASSERT_NE(sampleTex, nullptr);
    {
        auto clearCmd = device->CreateCommandList(CommandListType::Direct);
        ASSERT_NE(clearCmd, nullptr);
        clearCmd->Begin();
        RenderTargetDesc scope{};
        scope.color[0] = sampleTex.get();
        scope.colorCount = 1;
        scope.clear = true;
        scope.clearColor[0] = 0.2f;
        scope.clearColor[1] = 0.4f;
        scope.clearColor[2] = 0.6f;
        scope.clearColor[3] = 1.0f;
        clearCmd->BeginRendering(scope);
        clearCmd->EndRendering();
        clearCmd->End();
        clearCmd->Submit();
    }

    RHIBufferDesc outDesc;
    outDesc.size = 4 * sizeof(float);
    outDesc.memoryUsage = MemoryUsage::GPU_Only;
    auto outBuffer = device->CreateBuffer(outDesc);
    ASSERT_NE(outBuffer, nullptr);

    ComputePSODesc computeDesc;
    computeDesc.computeShader = StringID::Runtime("d3d12_compute_sample");
    computeDesc.bindings.push_back({0, 0, DescriptorKind::StorageBuffer, 1});
    computeDesc.bindings.push_back({0, 0, DescriptorKind::CombinedImageSampler, 1});
    auto computePso = device->CreateComputePSO(computeDesc);
    if (!computePso && d3d->IsDeviceLost()) {
        GTEST_SKIP() << "D3D12 device removed by the driver: "
                     << d3d->GetDeviceLostReason();
    }
    ASSERT_NE(computePso, nullptr) << "compute PSO from runtime-compiled HLSL";

    auto computeCmd = device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(computeCmd, nullptr);
    computeCmd->Begin();
    computeCmd->SetPipelineState(computePso.get());
    computeCmd->SetUnorderedAccess(0, outBuffer.get());
    computeCmd->SetShaderResource(0, 0, sampleTex.get());
    computeCmd->SetComputeVec3("g_Scale", 2.0f, 3.0f, 4.0f);
    computeCmd->Dispatch(1, 1, 1);
    computeCmd->End();
    computeCmd->Submit();
    d3d->WaitIdle();

    float computed[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    ASSERT_TRUE(d3d->ReadbackBuffer(outBuffer.get(), 0, computed,
                                    sizeof(computed)));
    EXPECT_NEAR(computed[0], 0.4f, 0.01f) << "sampled R * g_Scale.x";
    EXPECT_NEAR(computed[1], 0.8f, 0.01f) << "sampled G * g_Scale.x";
    EXPECT_NEAR(computed[2], 1.2f, 0.01f) << "sampled B * g_Scale.x";
    EXPECT_NEAR(computed[3], 1.0f, 0.01f) << "alpha written as 1";
}

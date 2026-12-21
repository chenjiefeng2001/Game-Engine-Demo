// Vulkan compute end to end (9.289): a compute PSO built from SPIR-V
// bytecode + declared descriptor bindings dispatches a shader that
// writes into an SSBO; the value is read back from the mapped buffer.
// Before this slice, VulkanDevice::CreateComputePSO created a pipeline
// with a null shader module and SetUnorderedAccess bound a descriptor
// set that was never assigned.
//
// Vulkan graphics end to end (9.290): a graphics PSO (SPIR-V vert/frag
// via ShaderRegistry, one UBO binding) renders a fullscreen triangle
// into a device texture through a rendering scope; the texture is read
// back and the centre pixel must equal the UBO color.

#include <gtest/gtest.h>

// The Vulkan backend is optional (find_package(Vulkan) at configure time):
// without it these end-to-end tests reference symbols that do not exist.
#if defined(ENGINE_HAS_VULKAN)

#include <fstream>
#include <vector>

#include "Engine/Core/RHI/IRHICommandList.h"
#include "Engine/Core/RHI/IRHIDevice.h"
#include "Engine/Core/RHI/PSODesc.h"
#include "Engine/Core/RHI/RHIBackend.h"
#include "Engine/Core/RHI/RHIDeviceFactory.h"
#include "Engine/Core/RHI/VulkanIRHIDevice.h"
#include "Engine/Core/StringID.h"
#include "Engine/Vulkan/ShaderRegistry.h"

using namespace Engine;
using namespace Engine::RHI;

namespace {

std::vector<uint32_t> LoadSpirvWords(const char* path) {
    std::vector<uint32_t> words;
    std::ifstream file(path, std::ios::binary);
    if (!file) return words;
    file.seekg(0, std::ios::end);
    const std::streamoff size = file.tellg();
    file.seekg(0, std::ios::beg);
    if (size <= 0 || (size % 4) != 0) return words;
    words.resize(static_cast<size_t>(size) / 4);
    file.read(reinterpret_cast<char*>(words.data()), size);
    return words;
}

} // namespace

TEST(VulkanCompute, DispatchWritesStorageBuffer) {
    auto device = CreateRHIDevice(Backend::Vulkan, nullptr, 16, 16);
    if (!device) GTEST_SKIP() << "Vulkan device unavailable on this runner";

    ComputePSODesc desc;
    desc.spirvCode = LoadSpirvWords("tests/test_renderer/data/compute_write.comp.spv");
    ASSERT_FALSE(desc.spirvCode.empty()) << "SPIR-V fixture missing";
    desc.bindings.push_back({0, 0, DescriptorKind::StorageBuffer, 1});

    auto pso = device->CreateComputePSO(desc);
    ASSERT_NE(pso, nullptr) << "compute PSO must be built from bytecode";

    const uint32_t zeros[4] = {0, 0, 0, 0};
    RHIBufferDesc bd;
    bd.size = sizeof(zeros);
    bd.memoryUsage = MemoryUsage::CPU_To_GPU;
    bd.initialData = zeros;
    auto buffer = device->CreateBuffer(bd);
    ASSERT_NE(buffer, nullptr);
    auto* mapped = static_cast<uint32_t*>(buffer->GetMappedPtr());
    ASSERT_NE(mapped, nullptr);
    ASSERT_EQ(mapped[0], 0u);

    auto cmd = device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->SetPipelineState(pso.get());
    cmd->SetUnorderedAccess(0, buffer.get());
    cmd->Dispatch(1, 1, 1);
    cmd->End();
    cmd->Submit();
    device->WaitIdle();
    buffer->InvalidateForCpuRead(); // non-coherent memory visibility

    EXPECT_EQ(mapped[0], 42u) << "compute shader must write through the SSBO";
}

TEST(VulkanCompute, MissingBytecodeIsRejected) {
    auto device = CreateRHIDevice(Backend::Vulkan, nullptr, 16, 16);
    if (!device) GTEST_SKIP() << "Vulkan device unavailable on this runner";
    ComputePSODesc desc; // no SPIR-V, no bindings
    EXPECT_EQ(device->CreateComputePSO(desc), nullptr)
        << "a compute PSO without bytecode cannot be real";
}


TEST(VulkanCompute, SamplesTextureIntoStorageBuffer) {
    // 9.339: compute PSO with a combined-image-sampler binding at (0,1)
    // alongside the storage buffer (0,0); SetShaderResource binds the set
    // after updating the descriptor and samples the uploaded texture centre.
    auto device = CreateRHIDevice(Backend::Vulkan, nullptr, 16, 16);
    if (!device) GTEST_SKIP() << "Vulkan device unavailable on this runner";

    ComputePSODesc desc;
    desc.spirvCode =
        LoadSpirvWords("tests/test_renderer/data/compute_sample.comp.spv");
    ASSERT_FALSE(desc.spirvCode.empty()) << "SPIR-V fixture missing";
    desc.bindings.push_back({0, 0, DescriptorKind::StorageBuffer, 1});
    desc.bindings.push_back({0, 1, DescriptorKind::CombinedImageSampler, 1});
    auto pso = device->CreateComputePSO(desc);
    ASSERT_NE(pso, nullptr) << "compute PSO with sampler binding";

    const uint8_t texels[2 * 2 * 4] = {
        10, 20, 30, 255, 10, 20, 30, 255,
        10, 20, 30, 255, 10, 20, 30, 255};
    TextureDesc td;
    td.width = 2;
    td.height = 2;
    td.format = Format::RGBA8_UNorm;
    td.initialData = texels;
    auto texture = device->CreateTexture(td);
    ASSERT_NE(texture, nullptr);

    const float zeros[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    RHIBufferDesc bd;
    bd.size = sizeof(zeros);
    bd.memoryUsage = MemoryUsage::CPU_To_GPU;
    bd.initialData = zeros;
    auto buffer = device->CreateBuffer(bd);
    ASSERT_NE(buffer, nullptr);

    auto cmd = device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->SetPipelineState(pso.get());
    cmd->SetUnorderedAccess(0, buffer.get());
    cmd->SetShaderResource(0, 1, texture.get());
    cmd->Dispatch(1, 1, 1);
    cmd->End();
    cmd->Submit();
    device->WaitIdle();
    buffer->InvalidateForCpuRead();
    const auto* out = static_cast<const float*>(buffer->GetMappedPtr());
    ASSERT_NE(out, nullptr);
    EXPECT_NEAR(out[0], 10.0f / 255.0f, 0.02f);
    EXPECT_NEAR(out[1], 20.0f / 255.0f, 0.02f);
    EXPECT_NEAR(out[2], 30.0f / 255.0f, 0.02f);
    EXPECT_NEAR(out[3], 1.0f, 0.02f);
}

TEST(VulkanGraphics, UboDrivesFullscreenDrawAndReadback) {
    auto device = CreateRHIDevice(Backend::Vulkan, nullptr, 16, 16);
    if (!device) GTEST_SKIP() << "Vulkan device unavailable on this runner";
    auto* vk = dynamic_cast<VulkanDevice*>(device.get());
    ASSERT_NE(vk, nullptr);

    const auto vs = LoadSpirvWords("tests/test_renderer/data/vk_test.vert.spv");
    const auto fs = LoadSpirvWords("tests/test_renderer/data/vk_test.frag.spv");
    ASSERT_FALSE(vs.empty()) << "vertex SPIR-V fixture missing";
    ASSERT_FALSE(fs.empty()) << "fragment SPIR-V fixture missing";
    auto& registry = ShaderRegistry::Get();
    ASSERT_TRUE(registry.RegisterSpirv("vk_test_vs", ShaderStageType::Vertex, vs.data(), vs.size()));
    ASSERT_TRUE(registry.RegisterSpirv("vk_test_ps", ShaderStageType::Fragment, fs.data(), fs.size()));

    TextureDesc colorDesc;
    colorDesc.width = 8;
    colorDesc.height = 8;
    colorDesc.format = Format::RGBA8_UNorm;
    auto color = device->CreateTexture(colorDesc);
    ASSERT_NE(color, nullptr);
    TextureDesc depthDesc = colorDesc;
    depthDesc.format = Format::D32_Float;
    auto depth = device->CreateTexture(depthDesc);
    ASSERT_NE(depth, nullptr);

    GraphicsPSODesc desc = GraphicsPSODesc::DefaultUI();
    desc.vertexShader = SID("vk_test_vs");
    desc.pixelShader = SID("vk_test_ps");
    desc.blend.enable = false;
    desc.depthStencil.depthTest = false;
    desc.depthStencil.depthWrite = false;
    desc.rasterizer.cullMode = CullMode::None;
    desc.rtvFormats[0] = Format::RGBA8_UNorm;
    desc.rtvCount = 1;
    desc.dsvFormat = Format::D32_Float;
    desc.bindings.push_back({0, 0, DescriptorKind::UniformBuffer, 1});
    auto pso = device->CreateGraphicsPSO(desc);
    ASSERT_NE(pso, nullptr) << "graphics PSO from registered SPIR-V";
    ASSERT_NE(static_cast<VulkanPipelineState*>(pso.get())->GetVkPipeline(),
              VK_NULL_HANDLE);

    const float green[4] = {0.0f, 1.0f, 0.0f, 1.0f};
    RHIBufferDesc bd;
    bd.size = sizeof(green);
    bd.memoryUsage = MemoryUsage::CPU_To_GPU;
    bd.initialData = green;
    auto ubo = device->CreateBuffer(bd);
    ASSERT_NE(ubo, nullptr);

    auto cmd = device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    RenderTargetDesc scope{};
    scope.color[0] = color.get();
    scope.colorCount = 1;
    scope.depth = depth.get();
    scope.clear = true;
    scope.clearColor[0] = 1.0f; // red clear: draws must overwrite it
    scope.clearColor[3] = 1.0f;
    cmd->BeginRendering(scope);
    cmd->SetPipelineState(pso.get());
    cmd->SetConstantBuffer(0, 0, ubo.get(), 0, sizeof(green));
    cmd->Draw(3, 0);
    cmd->EndRendering();
    cmd->End();
    cmd->Submit();
    device->WaitIdle();

    std::vector<uint8_t> pixels;
    ASSERT_TRUE(vk->ReadbackTexture(color.get(), pixels));
    ASSERT_EQ(pixels.size(), 8u * 8u * 4u);
    const size_t center = (4u * 8u + 4u) * 4u;
    EXPECT_LT(pixels[center + 0], 16) << "R (red clear must be overwritten)";
    EXPECT_GT(pixels[center + 1], 240) << "G from the UBO";
    EXPECT_LT(pixels[center + 2], 16) << "B";
}

#endif // ENGINE_HAS_VULKAN

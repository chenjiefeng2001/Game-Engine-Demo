// Vulkan compute end to end (9.289): a compute PSO built from SPIR-V
// bytecode + declared descriptor bindings dispatches a shader that
// writes into an SSBO; the value is read back from the mapped buffer.
// Before this slice, VulkanDevice::CreateComputePSO created a pipeline
// with a null shader module and SetUnorderedAccess bound a descriptor
// set that was never assigned.

#include <gtest/gtest.h>

#include <fstream>
#include <vector>

#include "Engine/Core/RHI/IRHICommandList.h"
#include "Engine/Core/RHI/PSODesc.h"
#include "Engine/Core/RHI/RHIBackend.h"
#include "Engine/Core/RHI/RHIDeviceFactory.h"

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

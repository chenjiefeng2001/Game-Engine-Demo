// D3D12 backend probe (9.293): device creation and the RHI surface the
// other backends already verify. Skips explicitly when the machine
// cannot provide a D3D12 device (no adapter / not Windows).

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

#include "Engine/Core/RHI/IRHICommandList.h"
#include "Engine/Core/RHI/PSODesc.h"
#include "Engine/Core/RHI/RHIBackend.h"
#include "Engine/Core/RHI/RHIDeviceFactory.h"

using namespace Engine;
using namespace Engine::RHI;

TEST(D3D12Device, CreatesDeviceAndReportsName) {
    auto device = CreateRHIDevice(Backend::D3D12, nullptr, 16, 16);
    if (!device) GTEST_SKIP() << "D3D12 device unavailable on this runner";
    EXPECT_NE(device->GetDeviceName(), nullptr);
    EXPECT_NE(std::string(device->GetDeviceName()).size(), 0u);
}

TEST(D3D12Device, BufferAndCommandListSmoke) {
    auto device = CreateRHIDevice(Backend::D3D12, nullptr, 16, 16);
    if (!device) GTEST_SKIP() << "D3D12 device unavailable on this runner";

    RHIBufferDesc bd;
    bd.size = 256;
    bd.memoryUsage = MemoryUsage::CPU_To_GPU;
    auto buffer = device->CreateBuffer(bd);
    ASSERT_NE(buffer, nullptr);
    EXPECT_EQ(buffer->GetSize(), 256u);

    auto cmd = device->CreateCommandList(CommandListType::Direct);
    ASSERT_NE(cmd, nullptr);
    cmd->Begin();
    cmd->End();
}

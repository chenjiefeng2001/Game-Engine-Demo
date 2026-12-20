// Wave 1 / 9.361: D3D12 teardown stress gate.
//
// Runs in its own process and forces the software adapter (WARP) with the
// pipeline-library cache disabled, then performs 10 complete
// create -> render -> readback -> destroy cycles. This isolates engine-side
// teardown ordering / COM lifetime / cross-device static residue from the
// physical driver path while keeping every cycle in one process so stale
// globals cannot hide between separate test runs.

#include <gtest/gtest.h>

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include "Engine/Core/RHI/D3D12IRHIDevice.h"
#include "Engine/Core/RHI/IRHICommandList.h"
#include "Engine/Core/RHI/PSODesc.h"
#include "Engine/Core/RHI/RHIDeviceFactory.h"

using namespace Engine;
using namespace Engine::RHI;

namespace {

constexpr int kTeardownRounds = 10;
constexpr uint32_t kSize = 8;

bool RunOneCycle(int round, std::string& error) {
    auto device = CreateRHIDevice(Backend::D3D12, nullptr, 16, 16);
    if (!device) {
        error = "D3D12 WARP device unavailable in round " +
                std::to_string(round);
        return false;
    }
    auto* d3d = dynamic_cast<D3D12Device*>(device.get());
    if (!d3d) {
        error = "factory did not return a D3D12Device";
        return false;
    }
    if (d3d->IsDeviceLost()) {
        error = std::string("device lost after create: ") +
                d3d->GetDeviceLostReason();
        return false;
    }

    TextureDesc colorDesc;
    colorDesc.width = kSize;
    colorDesc.height = kSize;
    colorDesc.format = Format::RGBA8_UNorm;
    auto color = device->CreateTexture(colorDesc);
    if (!color) {
        error = "CreateTexture failed in round " + std::to_string(round);
        return false;
    }

    RHIBufferDesc bufferDesc;
    bufferDesc.size = 256;
    bufferDesc.memoryUsage = MemoryUsage::CPU_To_GPU;
    auto buffer = device->CreateBuffer(bufferDesc);
    if (!buffer) {
        error = "CreateBuffer failed in round " + std::to_string(round);
        return false;
    }

    {
        auto cmd = device->CreateCommandList(CommandListType::Direct);
        if (!cmd) {
            error = "CreateCommandList failed in round " +
                    std::to_string(round);
            return false;
        }
        cmd->Begin();
        RenderTargetDesc scope{};
        scope.color[0] = color.get();
        scope.colorCount = 1;
        scope.clear = true;
        scope.clearColor[0] = 0.25f;
        scope.clearColor[1] = 0.5f;
        scope.clearColor[2] = 0.75f;
        scope.clearColor[3] = 1.0f;
        cmd->BeginRendering(scope);
        cmd->EndRendering();
        cmd->End();
        cmd->Submit();
        device->WaitIdle();
    }

    std::vector<uint8_t> pixels;
    if (!d3d->ReadbackTexture(color.get(), pixels) ||
        pixels.size() != kSize * kSize * 4u) {
        error = "ReadbackTexture failed in round " + std::to_string(round);
        return false;
    }
    const size_t center = (kSize / 2u * kSize + kSize / 2u) * 4u;
    if (pixels[center + 0] < 50 || pixels[center + 0] > 80 ||
        pixels[center + 1] < 110 || pixels[center + 1] > 150 ||
        pixels[center + 2] < 170 || pixels[center + 2] > 220) {
        error = "unexpected clear readback in round " +
                std::to_string(round);
        return false;
    }

    // Local resources (command list, buffer, texture) die before the device
    // destructor runs at scope exit.
    return true;
}

} // namespace

TEST(D3D12TeardownStress, WarpTenCreateRenderReadbackDestroyCycles) {
    if (std::getenv("ENGINE_D3D12_NO_TESTS")) {
        GTEST_SKIP() << "runner declares no usable D3D12 device";
    }
    std::string previousWarp =
        std::getenv("ENGINE_D3D12_WARP") ? std::getenv("ENGINE_D3D12_WARP") : "";
    std::string previousCache =
        std::getenv("ENGINE_D3D12_NO_PSO_CACHE")
            ? std::getenv("ENGINE_D3D12_NO_PSO_CACHE")
            : "";
    _putenv_s("ENGINE_D3D12_WARP", "1");
    _putenv_s("ENGINE_D3D12_NO_PSO_CACHE", "1");

    std::string error;
    bool ok = true;
    for (int round = 1; round <= kTeardownRounds; ++round) {
        if (!RunOneCycle(round, error)) {
            ADD_FAILURE() << error;
            ok = false;
            break;
        }
    }

    _putenv_s("ENGINE_D3D12_WARP", previousWarp.c_str());
    _putenv_s("ENGINE_D3D12_NO_PSO_CACHE", previousCache.c_str());
    EXPECT_TRUE(ok);
}

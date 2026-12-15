// DeferredLightingPass UBO wiring: Execute must allocate light/CSM
// payloads from its DynamicUBOAllocator, memcpy into the mapped
// region, and bind them at (set 0, binding 0/1) with dynamic offsets.
// The lights payload follows deferred_light.frag's LightsUBO layout
// (GPULight[256] + trailing lightCount); counts above the shader max
// clamp. EndFrame rewinds the ring so the next Execute reuses
// offset 0. Uses recording fakes (real fallback GPUMemoryAllocator
// so the allocator's mapped-ptr path is the production one).

#include <gtest/gtest.h>

#include <cstring>
#include <memory>
#include <vector>

#include "Engine/Core/RHI/GPUAllocatorFactory.h"
#include "Engine/Core/RHI/IRHIDevice.h"
#include "Engine/Rendering/DeferredLightingPass.h"

using namespace Engine;
using namespace Engine::RHI;
using namespace Engine::Rendering;

namespace {

class FakeBuffer final : public IRHIBuffer {
public:
    explicit FakeBuffer(uint64_t size) : m_Size(size), m_Storage(size, 0) {
        m_Alloc.mappedPtr = m_Storage.data();
        m_Alloc.mappedSize = size;
        m_Alloc.size = size;
        m_Alloc.requestedSize = size;
    }
    uint64_t GetSize() const noexcept override { return m_Size; }
    const GPUAllocation& GetAllocation() const noexcept override { return m_Alloc; }
    void* GetMappedPtr() const noexcept override {
        return const_cast<uint8_t*>(m_Storage.data());
    }
    const std::vector<uint8_t>& Storage() const { return m_Storage; }

private:
    uint64_t m_Size;
    std::vector<uint8_t> m_Storage;
    GPUAllocation m_Alloc;
};

class FakePSO final : public IRHIPipelineState {};

class FakeDevice final : public IRHIDevice {
public:
    bool Initialize(void*, uint32_t, uint32_t) override { return true; }
    std::shared_ptr<IRHIBuffer> CreateBuffer(const RHIBufferDesc& desc) override {
        ++createBufferCalls;
        lastBufferDesc = desc;
        lastBuffer = std::make_shared<FakeBuffer>(desc.size);
        return lastBuffer;
    }
    std::shared_ptr<IRHITexture> CreateTexture(const TextureDesc&) override { return nullptr; }
    std::shared_ptr<IRHIPipelineState> CreateGraphicsPSO(const GraphicsPSODesc&) override {
        return std::make_shared<FakePSO>();
    }
    std::shared_ptr<IRHIPipelineState> CreateComputePSO(const ComputePSODesc&) override {
        return std::make_shared<FakePSO>();
    }
    std::unique_ptr<IRHICommandList> CreateCommandList(CommandListType) override { return nullptr; }
    IRHICommandQueue* GetQueue(QueueType) override { return nullptr; }
    std::unique_ptr<IRHISwapChain> CreateSwapChain(const SwapChainDesc&) override { return nullptr; }
    void WaitIdle() override {}
    const char* GetDeviceName() const override { return "FakeDevice"; }

    int createBufferCalls = 0;
    RHIBufferDesc lastBufferDesc;
    std::shared_ptr<FakeBuffer> lastBuffer;

    void InstallFallbackAllocator() {
        GPUMemoryConfig cfg;
        cfg.deviceLocalBlockSize = 64 * 1024;
        cfg.hostVisibleBlockSize = 64 * 1024;
        cfg.framesInFlight = 2;
        cfg.trimFrameInterval = 0;
        SetMemoryAllocator(CreateGPUMemoryAllocator(AllocatorBackend::Fallback, cfg));
    }
};

struct CBCall {
    uint32_t set = 0;
    uint32_t binding = 0;
    IRHIBuffer* buffer = nullptr;
    uint64_t offset = 0;
    uint64_t size = 0;
};

class FakeCommandList final : public IRHICommandList {
public:
    void Begin() override {}
    void End() override {}
    void Reset() override {}
    void SetPipelineState(IRHIPipelineState* pso) override {
        ++pipelineSets;
        lastPipeline = pso;
    }
    void SetVertexBuffer(uint32, IRHIBuffer*, uint32, uint32) override {}
    void SetIndexBuffer(IRHIBuffer*, uint32) override {}
    void SetPrimitiveTopology(PrimitiveTopology) override {}
    void DrawIndexed(uint32, uint32, uint32) override {}
    void Draw(uint32 vertexCount, uint32) override {
        ++drawCalls;
        lastVertexCount = vertexCount;
    }
    void DrawIndexedIndirect(IRHIBuffer*, uint32) override {}
    void SetViewport(const Viewport&) override {}
    void SetScissorRect(const Rect&) override {}
    void ResourceBarrier(uint32, const ResourceBarrierDesc*) override {}
    void Dispatch(uint32_t, uint32_t, uint32_t) override {}
    void SetUnorderedAccess(uint32, IRHIBuffer*) override {}
    void SetConstantBuffer(uint32 set, uint32 binding, IRHIBuffer* buffer,
                           uint64_t offset, uint64_t size) override {
        constantBuffers.push_back({set, binding, buffer, offset, size});
    }
    void SetShaderResource(uint32, uint32, IRHITexture*) override {}
    CommandListType GetType() const noexcept override { return CommandListType::Direct; }

    int pipelineSets = 0;
    IRHIPipelineState* lastPipeline = nullptr;
    int drawCalls = 0;
    uint32_t lastVertexCount = 0;
    std::vector<CBCall> constantBuffers;
};

std::vector<GPULight> MakeLights(int count) {
    std::vector<GPULight> lights(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        GPULight& l = lights[static_cast<size_t>(i)];
        std::memset(&l, 0, sizeof(l));
        l.position = Vec3(1.0f * i, 2.0f, 3.0f);
        l.direction = Vec3(0.0f, -1.0f, 0.0f);
        l.color = Vec4(1.0f, 0.5f, 0.25f, 2.0f);
        l.range = 50.0f;
        l.type = static_cast<uint32>(LightType::Point);
    }
    return lights;
}

CSMUBOData MakeCsm() {
    CSMUBOData csm;
    std::memset(&csm, 0, sizeof(csm));
    csm.cascadeCount = 3;
    csm.shadowMapSize = 2048.0f;
    csm.shadowBias = 0.01f;
    csm.cascades[1].splitDepth = 17.5f;
    return csm;
}

} // namespace

TEST(DeferredLightingPass, InitializeCreatesOneMiBHostVisibleBuffer) {
    FakeDevice device;
    device.InstallFallbackAllocator();
    DeferredLightingPass pass;
    ASSERT_TRUE(pass.Initialize(device));
    EXPECT_TRUE(pass.IsInitialized());
    ASSERT_EQ(device.createBufferCalls, 1);
    EXPECT_EQ(device.lastBufferDesc.size, 1u * 1024u * 1024u);
    EXPECT_EQ(device.lastBufferDesc.memoryUsage, MemoryUsage::CPU_To_GPU);
}

TEST(DeferredLightingPass, ExecuteBindsLightsAndCsmWithContents) {
    FakeDevice device;
    device.InstallFallbackAllocator();
    DeferredLightingPass pass;
    ASSERT_TRUE(pass.Initialize(device));

    const std::vector<GPULight> lights = MakeLights(2);
    const CSMUBOData csm = MakeCsm();
    FakeCommandList cmd;
    pass.Execute(cmd, lights.data(), static_cast<uint32>(lights.size()), &csm);

    EXPECT_EQ(cmd.pipelineSets, 1);
    EXPECT_NE(cmd.lastPipeline, nullptr);
    EXPECT_EQ(cmd.drawCalls, 1);
    EXPECT_EQ(cmd.lastVertexCount, 3u);

    ASSERT_EQ(cmd.constantBuffers.size(), 2u);
    // Payload layout must match deferred_light.frag LightsUBO:
    // GPULight[256] + int lightCount + vec3 pad = 16400 bytes.
    constexpr uint64_t kLightsBlock = 256u * sizeof(GPULight) + 16u;
    constexpr uint64_t kAlignedLights = 16640u; // align256(16400)
    const CBCall& lightBind = cmd.constantBuffers[0];
    EXPECT_EQ(lightBind.set, 0u);
    EXPECT_EQ(lightBind.binding, 0u);
    EXPECT_EQ(lightBind.buffer, device.lastBuffer.get());
    EXPECT_EQ(lightBind.offset, 0u);
    EXPECT_EQ(lightBind.size, kLightsBlock);

    const CBCall& csmBind = cmd.constantBuffers[1];
    EXPECT_EQ(csmBind.set, 0u);
    EXPECT_EQ(csmBind.binding, 1u);
    EXPECT_EQ(csmBind.buffer, device.lastBuffer.get());
    EXPECT_EQ(csmBind.offset, kAlignedLights);
    EXPECT_EQ(csmBind.size, sizeof(CSMUBOData));

    const std::vector<uint8_t>& storage = device.lastBuffer->Storage();
    EXPECT_EQ(std::memcmp(storage.data(), lights.data(), sizeof(GPULight) * 2), 0);
    int32_t writtenCount = -1;
    std::memcpy(&writtenCount, storage.data() + 256u * sizeof(GPULight), sizeof(int32_t));
    EXPECT_EQ(writtenCount, 2);
    EXPECT_EQ(std::memcmp(storage.data() + kAlignedLights, &csm, sizeof(CSMUBOData)), 0);
}

TEST(DeferredLightingPass, ExecuteWithoutDataStillDrawsWithoutBinds) {
    FakeDevice device;
    device.InstallFallbackAllocator();
    DeferredLightingPass pass;
    ASSERT_TRUE(pass.Initialize(device));

    FakeCommandList cmd;
    pass.Execute(cmd, nullptr, 0, nullptr);
    EXPECT_EQ(cmd.pipelineSets, 1);
    EXPECT_TRUE(cmd.constantBuffers.empty());
    EXPECT_EQ(cmd.drawCalls, 1);
}

TEST(DeferredLightingPass, ExecuteBeforeInitRecordsNothing) {
    DeferredLightingPass pass;
    FakeCommandList cmd;
    const std::vector<GPULight> lights = MakeLights(1);
    pass.Execute(cmd, lights.data(), 1, nullptr);
    EXPECT_EQ(cmd.pipelineSets, 0);
    EXPECT_TRUE(cmd.constantBuffers.empty());
    EXPECT_EQ(cmd.drawCalls, 0);
}

TEST(DeferredLightingPass, ExecuteClampsLightsToShaderMax) {
    FakeDevice device;
    device.InstallFallbackAllocator();
    DeferredLightingPass pass;
    ASSERT_TRUE(pass.Initialize(device));

    // 300 lights exceed the shader's MAX_LIGHTS=256: payload clamps,
    // lightCount field reports 256, bind still happens.
    const std::vector<GPULight> lights = MakeLights(300);
    FakeCommandList cmd;
    pass.Execute(cmd, lights.data(), static_cast<uint32>(lights.size()), nullptr);
    ASSERT_EQ(cmd.constantBuffers.size(), 1u);
    EXPECT_EQ(cmd.constantBuffers[0].size, 256u * sizeof(GPULight) + 16u);
    EXPECT_EQ(cmd.drawCalls, 1);
    const std::vector<uint8_t>& storage = device.lastBuffer->Storage();
    int32_t writtenCount = -1;
    std::memcpy(&writtenCount, storage.data() + 256u * sizeof(GPULight), sizeof(int32_t));
    EXPECT_EQ(writtenCount, 256);
    EXPECT_EQ(std::memcmp(storage.data(), lights.data(), 256u * sizeof(GPULight)), 0);
}

TEST(DeferredLightingPass, SecondExecuteReusesRingStart) {
    FakeDevice device;
    device.InstallFallbackAllocator();
    DeferredLightingPass pass;
    ASSERT_TRUE(pass.Initialize(device));

    const std::vector<GPULight> lights = MakeLights(1);
    FakeCommandList first;
    pass.Execute(first, lights.data(), 1, nullptr);
    ASSERT_EQ(first.constantBuffers.size(), 1u);
    EXPECT_EQ(first.constantBuffers[0].offset, 0u);

    FakeCommandList second;
    pass.Execute(second, lights.data(), 1, nullptr);
    ASSERT_EQ(second.constantBuffers.size(), 1u)
        << "ring must rewind via EndFrame instead of overflowing";
    EXPECT_EQ(second.constantBuffers[0].offset, 0u);
}

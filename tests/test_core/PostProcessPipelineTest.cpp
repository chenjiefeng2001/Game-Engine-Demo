// PostProcessPipeline recording contract (9.226): Initialize creates
// a distinct PSO per effect (per-effect pixelShader SID defeats the
// shared-desc cache collapse); UploadParams allocates from the
// owned DynamicUBOAllocator, copies params into the mapped region,
// binds (0,0) and rewinds via EndFrame; Execute* free functions set
// pipeline/draw in stage order and skip null stages. Recording
// fakes mirror DeferredLightingPassTest (real fallback allocator).

#include <gtest/gtest.h>

#include <cmath>
#include <cstring>
#include <memory>
#include <vector>

#include "Engine/Core/RHI/GPUAllocatorFactory.h"
#include "Engine/Core/RHI/IRHIDevice.h"
#include "Engine/Rendering/PostProcessPipeline.h"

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
        lastBuffer = std::make_shared<FakeBuffer>(desc.size);
        return lastBuffer;
    }
    std::shared_ptr<IRHITexture> CreateTexture(const TextureDesc&) override { return nullptr; }
    std::shared_ptr<IRHIPipelineState> CreateGraphicsPSO(const GraphicsPSODesc&) override {
        ++createGraphicsPsoCalls;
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

    void InstallFallbackAllocator() {
        GPUMemoryConfig cfg;
        cfg.deviceLocalBlockSize = 64 * 1024;
        cfg.hostVisibleBlockSize = 64 * 1024;
        cfg.framesInFlight = 2;
        cfg.trimFrameInterval = 0;
        SetMemoryAllocator(CreateGPUMemoryAllocator(AllocatorBackend::Fallback, cfg));
    }

    int createBufferCalls = 0;
    int createGraphicsPsoCalls = 0;
    std::shared_ptr<FakeBuffer> lastBuffer;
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
        pipelineSequence.push_back(pso);
    }
    void SetVertexBuffer(uint32, IRHIBuffer*, uint32, uint32) override {}
    void SetIndexBuffer(IRHIBuffer*, uint32) override {}
    void SetPrimitiveTopology(PrimitiveTopology) override {}
    void DrawIndexed(uint32, uint32, uint32) override {}
    void Draw(uint32, uint32) override { ++drawCalls; }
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
    void SetGraphicsFloat(const char* name, float value) override {
        graphicsFloats.emplace_back(name ? name : "", value);
    }
    CommandListType GetType() const noexcept override { return CommandListType::Direct; }

    std::vector<IRHIPipelineState*> pipelineSequence;
    int drawCalls = 0;
    std::vector<CBCall> constantBuffers;
    std::vector<std::pair<std::string, float>> graphicsFloats;
};

} // namespace

// NOTE: must run first in this process — PSOCache is a singleton and
// the per-effect descs are created only on cache miss.
TEST(PostProcessPipeline, InitializeCreatesDistinctPsoPerEffect) {
    FakeDevice device;
    device.InstallFallbackAllocator();
    PostProcessPipeline pipeline;
    ASSERT_TRUE(pipeline.Initialize(device));
    EXPECT_TRUE(pipeline.IsInitialized());
    // Seven shader-backed effects (ColorGrading has no shader -> null).
    EXPECT_EQ(device.createGraphicsPsoCalls, 7);
    EXPECT_EQ(pipeline.GetPSO(PostProcessEffect::ColorGrading), nullptr);

    for (uint8_t a = 0; a < static_cast<uint8_t>(PostProcessEffect::COUNT); ++a) {
        auto* pa = pipeline.GetPSO(static_cast<PostProcessEffect>(a));
        if (a == static_cast<uint8_t>(PostProcessEffect::ColorGrading)) continue;
        ASSERT_NE(pa, nullptr) << "effect " << static_cast<int>(a);
        for (uint8_t b = static_cast<uint8_t>(a + 1);
             b < static_cast<uint8_t>(PostProcessEffect::COUNT); ++b) {
            if (b == static_cast<uint8_t>(PostProcessEffect::ColorGrading)) continue;
            EXPECT_NE(pa, pipeline.GetPSO(static_cast<PostProcessEffect>(b)))
                << "effects " << static_cast<int>(a) << "/" << static_cast<int>(b);
        }
    }

    // Second Initialize is a no-op.
    EXPECT_TRUE(pipeline.Initialize(device));
    EXPECT_EQ(device.createGraphicsPsoCalls, 7);
}

TEST(PostProcessPipeline, UploadParamsBindsCopiesAndRewinds) {
    FakeDevice device;
    device.InstallFallbackAllocator();
    PostProcessPipeline pipeline;
    ASSERT_TRUE(pipeline.Initialize(device));

    PostProcessUBO params;
    params.bloomIntensity = 2.5f;
    params.exposure = 1.5f;
    params.gamma = 2.2f;

    FakeCommandList cmd;
    pipeline.UploadParams(cmd, params);
    ASSERT_EQ(cmd.constantBuffers.size(), 1u);
    const CBCall& bind = cmd.constantBuffers[0];
    EXPECT_EQ(bind.set, 0u);
    EXPECT_EQ(bind.binding, 0u);
    EXPECT_EQ(bind.buffer, device.lastBuffer.get());
    EXPECT_EQ(bind.offset, 0u);
    EXPECT_EQ(bind.size, sizeof(PostProcessUBO));
    EXPECT_EQ(std::memcmp(device.lastBuffer->Storage().data(), &params,
                          sizeof(PostProcessUBO)),
              0);

    // EndFrame rewound the ring: next upload reuses offset 0.
    PostProcessUBO params2 = params;
    params2.bloomIntensity = 0.75f;
    pipeline.UploadParams(cmd, params2);
    ASSERT_EQ(cmd.constantBuffers.size(), 2u);
    EXPECT_EQ(cmd.constantBuffers[1].offset, 0u);
    EXPECT_EQ(std::memcmp(device.lastBuffer->Storage().data(), &params2,
                          sizeof(PostProcessUBO)),
              0);
}

TEST(PostProcessPipeline, UploadParamsBeforeInitializeSkips) {
    PostProcessPipeline pipeline;
    FakeCommandList cmd;
    pipeline.UploadParams(cmd, PostProcessUBO{});
    EXPECT_TRUE(cmd.constantBuffers.empty());
}

TEST(PostProcessPipelineExec, BloomSequenceAndNullGuards) {
    auto extract = std::make_shared<FakePSO>();
    auto down = std::make_shared<FakePSO>();
    auto up = std::make_shared<FakePSO>();
    auto composite = std::make_shared<FakePSO>();

    FakeCommandList cmd;
    ExecuteBloom(cmd, extract.get(), down.get(), up.get(), composite.get(), 3, 1.0f);
    const std::vector<IRHIPipelineState*> want = {
        extract.get(), down.get(), down.get(), down.get(),
        up.get(),      up.get(),   up.get(),   composite.get()};
    EXPECT_EQ(cmd.pipelineSequence, want);
    EXPECT_EQ(cmd.drawCalls, 8);

    FakeCommandList zeroMips;
    ExecuteBloom(zeroMips, extract.get(), down.get(), up.get(), composite.get(), 0);
    EXPECT_EQ(zeroMips.pipelineSequence.size(), 2u);
    EXPECT_EQ(zeroMips.drawCalls, 2);

    FakeCommandList nullDown;
    ExecuteBloom(nullDown, extract.get(), nullptr, up.get(), composite.get(), 2);
    EXPECT_EQ(nullDown.pipelineSequence.size(), 4u); // extract + 2 up + composite
    EXPECT_EQ(nullDown.drawCalls, 4);
}

TEST(PostProcessPipelineExec, ToneMappingAndTaaSingleDraw) {
    auto pso = std::make_shared<FakePSO>();
    FakeCommandList cmd;
    ExecuteToneMapping(cmd, pso.get(), 1.5f, 2.2f);
    EXPECT_EQ(cmd.pipelineSequence.size(), 1u);
    EXPECT_EQ(cmd.drawCalls, 1);
    ExecuteTAAResolve(cmd, pso.get(), 0.95f);
    EXPECT_EQ(cmd.drawCalls, 2);
    // History weight is pushed as a graphics uniform and clamped.
    ASSERT_EQ(cmd.graphicsFloats.size(), 1u);
    EXPECT_EQ(cmd.graphicsFloats[0].first, "u_BlendFactor");
    EXPECT_FLOAT_EQ(cmd.graphicsFloats[0].second, 0.95f);
    ExecuteTAAResolve(cmd, pso.get(), 2.5f);
    EXPECT_FLOAT_EQ(cmd.graphicsFloats.back().second, 1.0f);
    ExecuteTAAResolve(cmd, pso.get(), -1.0f);
    EXPECT_FLOAT_EQ(cmd.graphicsFloats.back().second, 0.0f);

    FakeCommandList nullCmd;
    ExecuteToneMapping(nullCmd, nullptr);
    ExecuteTAAResolve(nullCmd, nullptr);
    EXPECT_TRUE(nullCmd.pipelineSequence.empty());
    EXPECT_EQ(nullCmd.drawCalls, 0);
    EXPECT_TRUE(nullCmd.graphicsFloats.empty())
        << "null PSO must not push uniforms";
}

TEST(PostProcessPipelineExec, HaltonAndJitter) {
    EXPECT_FLOAT_EQ(HaltonSequence(0, 2), 0.0f);
    EXPECT_FLOAT_EQ(HaltonSequence(1, 2), 0.5f);
    EXPECT_FLOAT_EQ(HaltonSequence(2, 2), 0.25f);
    EXPECT_FLOAT_EQ(HaltonSequence(3, 2), 0.75f);
    EXPECT_FLOAT_EQ(HaltonSequence(4, 2), 0.125f);
    EXPECT_NEAR(HaltonSequence(1, 3), 1.0f / 3.0f, 1e-6f);
    EXPECT_NEAR(HaltonSequence(2, 3), 2.0f / 3.0f, 1e-6f);

    float jx = 1.0f, jy = 1.0f;
    GetJitterOffset(0, 1920, 1080, jx, jy); // Halton(1,2)=0.5 -> 0 offset
    EXPECT_FLOAT_EQ(jx, 0.0f);
    EXPECT_NEAR(jy, (-1.0f / 3.0f) / 1080.0f, 1e-9f);
    GetJitterOffset(1, 1920, 1080, jx, jy); // Halton(2,2)=0.25
    EXPECT_NEAR(jx, -0.5f / 1920.0f, 1e-9f);
}

// AutoPipelineLayout reflection merge + cache key semantics:
// bindings shared across stages merge into one entry with OR-ed
// stage flags taken from the actual reflecting stage (not guessed
// from the set index); geometry stage participates; the sorted
// result makes ComputeKey iteration-order independent; the
// singleton cache dedupes by key (backend creation is still a
// placeholder — no RHI pipeline-layout API exists yet).

#include <gtest/gtest.h>

#include <memory>
#include <vector>

#include "Engine/Core/RHI/IRHIDevice.h"
#include "Engine/Core/RHI/IRHICommandList.h"
#include "Engine/Rendering/AutoPipelineLayout.h"

using namespace Engine;
using namespace Engine::Rendering;

namespace {

UniformBlock UB(const char* name, uint32_t set, uint32_t binding) {
    UniformBlock ub;
    ub.name = name;
    ub.set = set;
    ub.binding = binding;
    return ub;
}

SamplerInfo Sampler(const char* name, uint32_t set, uint32_t binding) {
    SamplerInfo s;
    s.name = name;
    s.set = set;
    s.binding = binding;
    return s;
}

constexpr uint32_t kVertex = 1u << 0;
constexpr uint32_t kFragment = 1u << 1;
constexpr uint32_t kGeometry = 1u << 3;
constexpr uint32_t kCompute = 1u << 2;

class FakeDevice final : public RHI::IRHIDevice {
public:
    bool Initialize(void*, uint32_t, uint32_t) override { return true; }
    std::shared_ptr<RHI::IRHIBuffer> CreateBuffer(const RHI::RHIBufferDesc&) override {
        return nullptr;
    }
    std::shared_ptr<RHI::IRHITexture> CreateTexture(const RHI::TextureDesc&) override {
        return nullptr;
    }
    std::shared_ptr<RHI::IRHIPipelineState> CreateGraphicsPSO(
        const RHI::GraphicsPSODesc&) override {
        return nullptr;
    }
    std::shared_ptr<RHI::IRHIPipelineState> CreateComputePSO(
        const RHI::ComputePSODesc&) override {
        return nullptr;
    }
    std::unique_ptr<RHI::IRHICommandList> CreateCommandList(
        RHI::CommandListType) override {
        return nullptr;
    }
    RHI::IRHICommandQueue* GetQueue(RHI::QueueType) override { return nullptr; }
    std::unique_ptr<RHI::IRHISwapChain> CreateSwapChain(
        const RHI::SwapChainDesc&) override {
        return nullptr;
    }
    void WaitIdle() override {}
    const char* GetDeviceName() const override { return "FakeDevice"; }
};

} // namespace

TEST(AutoPipelineLayout, MergesSameBindingAcrossStagesWithOrFlags) {
    ShaderReflectionData reflection;
    reflection.vertex.uniformBlocks.push_back(UB("Camera", 0, 0));
    reflection.fragment.uniformBlocks.push_back(UB("Camera", 0, 0));
    reflection.fragment.samplers.push_back(Sampler("Albedo", 0, 1));

    const PipelineLayoutDesc desc = PipelineLayoutDesc::FromReflection(reflection);
    ASSERT_EQ(desc.bindings.size(), 2u);
    EXPECT_EQ(desc.bindings[0].type, DescriptorType::UniformBuffer);
    EXPECT_EQ(desc.bindings[0].stageFlags, kVertex | kFragment);
    EXPECT_EQ(desc.bindings[1].type, DescriptorType::SampledImage);
    EXPECT_EQ(desc.bindings[1].stageFlags, kFragment);
}

TEST(AutoPipelineLayout, StageFlagsComeFromStageNotSetIndex) {
    ShaderReflectionData reflection;
    // Set 0 in the fragment stage only: old heuristic wrongly
    // reported this as a vertex-stage binding.
    reflection.fragment.uniformBlocks.push_back(UB("FragOnly", 0, 0));
    reflection.compute.samplers.push_back(Sampler("CompTex", 7, 2));

    const PipelineLayoutDesc desc = PipelineLayoutDesc::FromReflection(reflection);
    ASSERT_EQ(desc.bindings.size(), 2u);
    EXPECT_EQ(desc.bindings[0].stageFlags, kFragment);
    EXPECT_EQ(desc.bindings[1].stageFlags, kCompute);
}

TEST(AutoPipelineLayout, GeometryStageAndPushConstantMax) {
    ShaderReflectionData reflection;
    reflection.vertex.pushConstantSize = 16;
    reflection.geometry.uniformBlocks.push_back(UB("Geo", 2, 3));
    reflection.geometry.pushConstantSize = 48;
    reflection.fragment.pushConstantSize = 32;

    const PipelineLayoutDesc desc = PipelineLayoutDesc::FromReflection(reflection);
    ASSERT_EQ(desc.bindings.size(), 1u);
    EXPECT_EQ(desc.bindings[0].stageFlags, kGeometry);
    EXPECT_EQ(desc.pushConstantSize, 48u);
}

TEST(AutoPipelineLayout, BindingsSortedBySetBindingType) {
    ShaderReflectionData reflection;
    reflection.fragment.samplers.push_back(Sampler("B", 1, 0));
    reflection.vertex.uniformBlocks.push_back(UB("A", 0, 5));
    reflection.vertex.samplers.push_back(Sampler("C", 0, 1));
    reflection.fragment.uniformBlocks.push_back(UB("D", 0, 1));

    const PipelineLayoutDesc desc = PipelineLayoutDesc::FromReflection(reflection);
    ASSERT_EQ(desc.bindings.size(), 4u);
    // (0,1,UB) < (0,1,Sampled) < (0,5,UB) < (1,0,Sampled)
    EXPECT_EQ(desc.bindings[0].set, 0u);
    EXPECT_EQ(desc.bindings[0].binding, 1u);
    EXPECT_EQ(desc.bindings[0].type, DescriptorType::UniformBuffer);
    EXPECT_EQ(desc.bindings[1].set, 0u);
    EXPECT_EQ(desc.bindings[1].binding, 1u);
    EXPECT_EQ(desc.bindings[1].type, DescriptorType::SampledImage);
    EXPECT_EQ(desc.bindings[2].binding, 5u);
    EXPECT_EQ(desc.bindings[3].set, 1u);
}

TEST(AutoPipelineLayout, ComputeKeyStableAndSensitive) {
    ShaderReflectionData a;
    a.vertex.uniformBlocks.push_back(UB("U0", 0, 0));
    a.fragment.uniformBlocks.push_back(UB("U0", 0, 0));
    a.fragment.samplers.push_back(Sampler("S1", 0, 1));

    ShaderReflectionData b;
    b.fragment.uniformBlocks.push_back(UB("U0", 0, 0));
    b.vertex.uniformBlocks.push_back(UB("U0", 0, 0));
    b.fragment.samplers.push_back(Sampler("S1", 0, 1));

    const LayoutKey ka = PipelineLayoutDesc::FromReflection(a).ComputeKey();
    const LayoutKey kb = PipelineLayoutDesc::FromReflection(b).ComputeKey();
    EXPECT_EQ(ka, kb);

    // Same binding, narrower stage coverage -> different key.
    ShaderReflectionData c;
    c.vertex.uniformBlocks.push_back(UB("U0", 0, 0));
    c.fragment.samplers.push_back(Sampler("S1", 0, 1));
    EXPECT_NE(PipelineLayoutDesc::FromReflection(c).ComputeKey(), ka);

    // Empty descs key equal to each other, differ from non-empty.
    const LayoutKey empty1 = PipelineLayoutDesc{}.ComputeKey();
    const LayoutKey empty2 = PipelineLayoutDesc{}.ComputeKey();
    EXPECT_EQ(empty1, empty2);
    EXPECT_NE(empty1, ka);
}

TEST(AutoPipelineLayout, EnsureLayoutCachesByKey) {
    AutoPipelineLayoutCache& cache = AutoPipelineLayoutCache::Get();
    cache.Clear();
    FakeDevice device;

    ShaderReflectionData a;
    a.vertex.uniformBlocks.push_back(UB("U0", 0, 0));
    ShaderReflectionData b;
    b.vertex.uniformBlocks.push_back(UB("U0", 0, 1));

    void* ha = cache.EnsureLayout(a, device);
    ASSERT_NE(ha, nullptr);
    EXPECT_EQ(cache.GetCacheSize(), 1u);

    void* ha2 = cache.EnsureLayout(a, device);
    EXPECT_EQ(ha2, ha);
    EXPECT_EQ(cache.GetCacheSize(), 1u);

    void* hb = cache.EnsureLayout(b, device);
    EXPECT_NE(hb, nullptr);
    EXPECT_EQ(cache.GetCacheSize(), 2u);

    cache.Clear();
    EXPECT_EQ(cache.GetCacheSize(), 0u);
}

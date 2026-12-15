/**
 * @file AutoPipelineLayout.cpp
 * @brief 自动 PipelineLayout 缓存实现
 */

#include "Engine/Rendering/AutoPipelineLayout.h"
#include "Engine/Core/Log.h"
#include <cstring>
#include <algorithm>

namespace {
    Engine::Logger s_Log("AutoLayout");
}

namespace Engine {
namespace Rendering {

    // ════════════════════════════════════════════════════════
    // ShaderStageType 枚举值（用于 stageFlags 位掩码）
    // ════════════════════════════════════════════════════════
    namespace {
        constexpr uint32_t kStageVertex   = 1u << 0;
        constexpr uint32_t kStageFragment = 1u << 1;
        constexpr uint32_t kStageCompute  = 1u << 2;
        constexpr uint32_t kStageGeometry = 1u << 3;
        constexpr uint32_t kStageTessCtrl = 1u << 4;
        constexpr uint32_t kStageTessEval = 1u << 5;
        // (stageFlags 按反射实际所在阶段赋值，不再按 set 号猜测——9.227)
    }

    // ════════════════════════════════════════════════════════
    // PipelineLayoutDesc::FromReflection — 从反射数据生成描述
    // ════════════════════════════════════════════════════════
    PipelineLayoutDesc PipelineLayoutDesc::FromReflection(
        const ShaderReflectionData& reflection)
    {
        PipelineLayoutDesc desc;

        // 逐阶段合并：真实阶段位来自反射所在阶段（此前按 set 号猜测
        // 阶段是错的）；同一 (set,binding,type) 在多阶段出现时合并为
        // 一条并或运算 stageFlags（此前 GetAll* 展平后产生重复条目）。
        const auto addBinding = [&desc](uint32_t set, uint32_t binding,
                                        DescriptorType type,
                                        uint32_t stageFlag) {
            for (auto& existing : desc.bindings) {
                if (existing.set == set && existing.binding == binding &&
                    existing.type == type) {
                    existing.stageFlags |= stageFlag;
                    return;
                }
            }
            DescriptorBinding b;
            b.set = set;
            b.binding = binding;
            b.type = type;
            b.count = 1;
            b.stageFlags = stageFlag;
            desc.bindings.push_back(b);
        };

        const struct {
            const StageReflection* stage;
            uint32_t flag;
        } stages[] = {
            {&reflection.vertex,   kStageVertex},
            {&reflection.fragment, kStageFragment},
            {&reflection.geometry, kStageGeometry},
            {&reflection.compute,  kStageCompute},
        };
        for (const auto& entry : stages) {
            for (const auto& ub : entry.stage->uniformBlocks) {
                addBinding(ub.set, ub.binding,
                           DescriptorType::UniformBuffer, entry.flag);
            }
            for (const auto& sampler : entry.stage->samplers) {
                addBinding(sampler.set, sampler.binding,
                           DescriptorType::SampledImage, entry.flag);
            }
            desc.pushConstantSize =
                std::max(desc.pushConstantSize, entry.stage->pushConstantSize);
        }

        // 按 (set, binding, type) 排序，保证 ComputeKey 与反射迭代序无关
        std::sort(desc.bindings.begin(), desc.bindings.end(),
            [](const DescriptorBinding& a, const DescriptorBinding& b) {
                if (a.set != b.set) return a.set < b.set;
                if (a.binding != b.binding) return a.binding < b.binding;
                return static_cast<uint8_t>(a.type) <
                       static_cast<uint8_t>(b.type);
            });

        return desc;
    }

    // ════════════════════════════════════════════════════════
    // PipelineLayoutDesc::ComputeKey — 计算哈希缓存键
    // ════════════════════════════════════════════════════════
    LayoutKey PipelineLayoutDesc::ComputeKey() const noexcept {
        // FNV-1a 哈希
        constexpr uint64_t kFNVOffsetBasis = 14695981039346656037ULL;
        constexpr uint64_t kFNVPrime       = 1099511628211ULL;

        uint64_t hash = kFNVOffsetBasis;

        auto update = [&](const void* data, size_t size) {
            const uint8_t* bytes = static_cast<const uint8_t*>(data);
            for (size_t i = 0; i < size; ++i) {
                hash ^= static_cast<uint64_t>(bytes[i]);
                hash *= kFNVPrime;
            }
        };

        // 编码所有绑定信息到哈希
        for (const auto& b : bindings) {
            update(&b.set, sizeof(b.set));
            update(&b.binding, sizeof(b.binding));
            update(&b.type, sizeof(b.type));
            update(&b.count, sizeof(b.count));
            update(&b.stageFlags, sizeof(b.stageFlags));
        }
        update(&pushConstantSize, sizeof(pushConstantSize));

        LayoutKey key;
        key.hash = hash;
        return key;
    }

    // ════════════════════════════════════════════════════════
    // AutoPipelineLayoutCache::EnsureLayout
    // ════════════════════════════════════════════════════════
    void* AutoPipelineLayoutCache::EnsureLayout(
        const ShaderReflectionData& reflection,
        RHI::IRHIDevice& device)
    {
        auto desc = PipelineLayoutDesc::FromReflection(reflection);
        auto key  = desc.ComputeKey();

        {
            std::lock_guard<std::mutex> lock(m_Mutex);

            auto it = m_Cache.find(key.hash);
            if (it != m_Cache.end()) {
                it->second.refCount++;
                return it->second.handle;
            }
        }

        // 未命中 → 创建新的
        void* handle = CreatePipelineLayout(desc, device);
        if (!handle) {
            s_Log.Error("Failed to create PipelineLayout from reflection");
            return nullptr;
        }

        {
            std::lock_guard<std::mutex> lock(m_Mutex);
            m_Cache[key.hash] = {handle, 1};
        }

        s_Log.Info("Created PipelineLayout (hash={:016x}, {} bindings, pushConstant={} bytes)",
                   key.hash, desc.bindings.size(), desc.pushConstantSize);
        return handle;
    }

    // ════════════════════════════════════════════════════════
    // AutoPipelineLayoutCache::CreatePipelineLayout
    // ════════════════════════════════════════════════════════
    void* AutoPipelineLayoutCache::CreatePipelineLayout(
        const PipelineLayoutDesc& desc,
        RHI::IRHIDevice& device)
    {
        // ── 桥接到 RHI 层 ──
        // 这里生成与后端无关的中间描述，供 Vulkan/D3D12 后端消费
        //
        // 对于 Vulkan:
        //   1. 将 DescriptorBinding 转换为 VkDescriptorSetLayoutBinding
        //   2. 分组到 VkDescriptorSetLayoutCreateInfo（按 set 索引）
        //   3. 创建 VkPipelineLayout
        //
        // 对于 D3D12:
        //   1. 转换为 D3D12_ROOT_PARAMETER 数组
        //   2. 创建 ID3D12RootSignature
        //
        // 当前返回占位符指针，待具体 RHI 后端实现后填充。
        //
        // 由于不同 RHI 后端的实现差异较大，此处预留扩展点。
        // 具体 Vulkan 实现应在 CreateVulkanPipelineLayout(desc) 中完成，
        // 并调用 device 上的相应方法。
        //
        // 例如 Vulkan 下：
        //   auto vkDevice = static_cast<VulkanDevice*>(&device);
        //   return vkDevice->CreatePipelineLayoutFromDesc(desc);
        //
        // 目前返回非空占位符表明创建成功

        (void)desc;
        (void)device;
        return reinterpret_cast<void*>(static_cast<uintptr_t>(0xDEADBEEF));
    }

    // ════════════════════════════════════════════════════════
    // AutoPipelineLayoutCache::Clear
    // ════════════════════════════════════════════════════════
    void AutoPipelineLayoutCache::Clear() {
        std::lock_guard<std::mutex> lock(m_Mutex);
        // 在实际 RHI 后端中，此处应释放所有 VkDescriptorSetLayout / RootSignature
        m_Cache.clear();
        s_Log.Info("AutoPipelineLayoutCache cleared");
    }

} // namespace Rendering
} // namespace Engine
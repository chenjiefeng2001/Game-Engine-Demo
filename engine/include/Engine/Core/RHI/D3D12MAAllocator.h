#pragma once

/**
 * @file D3D12MAAllocator.h
 * @brief D3D12 Memory Allocator 后端的 IGPUMemoryAllocator 实现（仅 Windows）
 *
 * 设计边界：
 *   - 公共头不引入 d3d12.h / D3D12MemAlloc.h；所有 D3D12 类型隐藏在 Impl 中。
 *   - 分配器必须先通过 InitializeWithD3D12() 附加原生设备/适配器，
 *     再通过 Initialize(config) 或直接由带原生句柄的工厂重载创建。
 *   - 没有原生设备时 Initialize() 诚实地返回 false，绝不伪装成功或回退到软件实现。
 */

#include "Engine/Core/RHI/IGPUMemoryAllocator.h"
#include <memory>

namespace Engine {
namespace RHI {

    class D3D12MAAllocator final : public IGPUMemoryAllocator {
    public:
        D3D12MAAllocator();
        ~D3D12MAAllocator() override;

        D3D12MAAllocator(const D3D12MAAllocator&) = delete;
        D3D12MAAllocator& operator=(const D3D12MAAllocator&) = delete;

        // ── IGPUMemoryAllocator ──────────────────────────────────────

        bool Initialize(const GPUMemoryConfig& config) override;
        void Shutdown() override;
        bool IsReady() const noexcept override;

        GPUAllocation CreateBuffer(
            const BufferDesc& desc,
            MemoryUsage usage = MemoryUsage::GPU_Only,
            AllocationStrategy strategy = AllocationStrategy::Buddy,
            GPUResourceType resourceType = GPUResourceType::Buffer_Static,
            const char* debugTag = nullptr) override;

        GPUAllocation CreateImage(
            const ImageDesc& desc,
            MemoryUsage usage = MemoryUsage::GPU_Only,
            AllocationStrategy strategy = AllocationStrategy::Buddy,
            GPUResourceType resourceType = GPUResourceType::Texture_2D,
            const char* debugTag = nullptr) override;

        GPUAllocation Allocate(
            uint64 size,
            uint64 alignment,
            MemoryUsage usage = MemoryUsage::GPU_Only,
            uint32 memoryTypeBits = 0,
            AllocationStrategy strategy = AllocationStrategy::Buddy,
            ResourceNature nature = ResourceNature::Unknown,
            GPUResourceType resourceType = GPUResourceType::Unknown,
            const char* debugTag = nullptr) override;

        void Deallocate(GPUAllocation& allocation) override;

        using IGPUMemoryAllocator::AllocateStatic;
        using IGPUMemoryAllocator::AllocateDynamic;
        using IGPUMemoryAllocator::AllocateStaging;
        using IGPUMemoryAllocator::AllocateReadback;

        void FlushAllocation(const GPUAllocation& allocation,
                             uint64 offset = 0, uint64 size = 0) override;
        void InvalidateAllocation(const GPUAllocation& allocation,
                                  uint64 offset = 0, uint64 size = 0) override;

        void Defragment() override;
        void Trim() override;
        void EndFrame() override;

        MemoryStats GetStats() const override;
        std::string DumpStats() const override;
        void LogStats() const override;

        void SetOOMCallback(OOMCallback callback, void* userData) override;

        std::vector<MemoryBlockStats> GetPerBlockStats() const override;
        void UpdateConfig(const GPUMemoryConfig& config) override;
        const GPUMemoryConfig& GetConfig() const noexcept override;

        // ── D3D12MA 专有入口 ────────────────────────────────────────

        /**
         * @brief 附加原生 D3D12 设备与 DXGI 适配器并创建 D3D12MA::Allocator
         *
         * @param device   ID3D12Device*（必需）
         * @param adapter  IDXGIAdapter*（可选，为空时从 device 查询）
         * @param flags    D3D12MA::ALLOCATOR_FLAGS 位掩码；0 = 推荐默认值
         * @return 成功 true；无设备或非 Windows 平台返回 false
         *
         * 若尚未调用 Initialize(config)，将使用默认配置创建后端；
         * 之后调用 Initialize(config) 只会更新引擎侧配置。
         */
        bool InitializeWithD3D12(void* device, void* adapter, uint32_t flags = 0);

    private:
        struct Impl;
        std::unique_ptr<Impl> m_Impl;
    };

    /** 当前平台是否编译了可用的 D3D12MA 后端 */
    bool HasD3D12MASupport() noexcept;

    /** 创建未绑定设备的 D3D12MA 分配器（需随后调用 InitializeWithD3D12） */
    std::unique_ptr<IGPUMemoryAllocator> CreateD3D12MAAllocator();

} // namespace RHI
} // namespace Engine

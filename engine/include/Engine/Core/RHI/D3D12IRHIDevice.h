#pragma once

/**
 * @file D3D12IRHIDevice.h
 * @brief Direct3D 12 设备实现 — IRHIDevice 接口 + D3D12MA 集成
 *
 * 设计要点：
 *   - D3D12MA (D3D12 Memory Allocator) 管理所有显存分配
 *   - 固定图形/计算根签名，着色器字节码由 D3D12ShaderRegistry 按 StringID 解析
 *   - Shader-visible CBV/SRV/UAV 堆按帧分片，RTV/DSV 使用 CPU 堆空闲表
 *   - 基础 Transition/UAV/Aliasing 屏障；不做 Enhanced Barriers 自动推导
 *   - 设备移除检测（IsDeviceLost / GetDeviceRemovedReason），不做自动重建
 */

#include "Engine/Core/RHI/IRHIDevice.h"
#include "Engine/Core/RHI/IRHICommandList.h"
#include "Engine/Core/RHI/ShaderReflection.h"
#include <d3d12.h>
#include <memory>

namespace Engine {
namespace RHI {

    /** 查询 D3D12 运行时是否可用 */
    bool HasD3D12Support() noexcept;

    /** 创建 D3D12 设备 */
    std::unique_ptr<IRHIDevice> CreateD3D12Device();

    /** 获取 D3D12 适配器信息 */
    std::string GetD3D12AdapterInfo() noexcept;

    // ══════════════════════════════════════════════════════
    // D3D12 Device
    // ══════════════════════════════════════════════════════
    class D3D12Device final : public IRHIDevice {
    public:
        D3D12Device();
        ~D3D12Device() override;

        std::shared_ptr<IRHIBuffer> CreateBuffer(const RHIBufferDesc& desc) override;
        std::shared_ptr<IRHITexture> CreateTexture(const TextureDesc& desc) override;
        std::shared_ptr<IRHIPipelineState> CreateGraphicsPSO(const GraphicsPSODesc& desc) override;
        std::shared_ptr<IRHIPipelineState> CreateComputePSO(const ComputePSODesc& desc) override;
        std::unique_ptr<IRHICommandList> CreateCommandList(CommandListType t) override;
        IRHICommandQueue* GetQueue(QueueType type) override;
        std::unique_ptr<IRHISwapChain> CreateSwapChain(const SwapChainDesc& desc) override;
        void WaitIdle() override;
        void Shutdown();
        const char* GetDeviceName() const override;

        bool Initialize(void* windowHandle, uint32_t width, uint32_t height);

        /** 获取全局图形根签名（命令列表录制时绑定）。 */
        ID3D12RootSignature* GetGlobalRootSignature() const;

        /** 获取计算根签名；未初始化时可能为 nullptr。 */
        ID3D12RootSignature* GetComputeRootSignature() const;

        /** 设备是否已被移除/重置。检测到后在 WaitIdle/Present 中快速失败。 */
        bool IsDeviceLost() const noexcept;

        /** 设备移除原因（仅 IsDeviceLost() 为真时有意义）。 */
        const char* GetDeviceLostReason() const noexcept;

        /** D3D12 在支持时间戳查询时返回 true。 */
        bool SupportsGpuTimestamps() const override;

        /**
         * @brief 回读纹理到 CPU（RGBA8 布局，行紧凑）
         *
         * 9.294：像素级验证的前提（此前 D3D12 无任何回读路径）。
         * 以 READBACK 堆缓冲 + 一次性命令列表拷贝实现，等待栅栏后映射。
         * 目前按每像素 4 字节解释（RGBA8/BGRA8 类格式）。
         */
        bool ReadbackTexture(IRHITexture* texture, std::vector<uint8_t>& out);

        /**
         * @brief 回读缓冲区间到 CPU（9.295）
         *
         * READBACK 堆暂存 + CopyBufferRegion + 栅栏等待 + 映射拷贝。
         * 计算着色器的 UAV 写结果即经此验证。
         */
        bool ReadbackBuffer(IRHIBuffer* buffer, uint64_t offset, void* out,
                            size_t size);

    private:
        struct Impl;
        std::unique_ptr<Impl> m_Impl;
        friend class D3D12SwapChain;
        friend class D3D12CommandList;

        D3D12_CPU_DESCRIPTOR_HANDLE GetTextureRtv(IRHITexture* texture);
        D3D12_CPU_DESCRIPTOR_HANDLE GetTextureDsv(IRHITexture* texture);
        void TransitionTexture(IRHITexture* texture, D3D12_RESOURCE_STATES state,
                               ID3D12GraphicsCommandList* list);
    };

    // ══════════════════════════════════════════════════════
    // D3D12 Command List
    // ══════════════════════════════════════════════════════
    class D3D12CommandList final : public IRHICommandList {
    public:
        D3D12CommandList();
        ~D3D12CommandList() override;

        void Begin() override;
        void End() override;
        void Submit() override;
        void Reset() override;
        void BeginRendering(const RenderTargetDesc& desc) override;
        void EndRendering() override;
        void SetPipelineState(IRHIPipelineState* pso) override;
        void SetVertexBuffer(uint32 slot, IRHIBuffer* buf, uint32 stride, uint32 off) override;
        void SetIndexBuffer(IRHIBuffer* buf, uint32 off) override;
        void SetPrimitiveTopology(PrimitiveTopology topo) override;
        void DrawIndexed(uint32 idxCount, uint32 startIdx, uint32 baseVtx) override;
        void DrawIndexedInstanced(uint32 indexCount, uint32 instanceCount,
                                  uint32 startIndex, uint32 baseVertex,
                                  uint32 startInstance) override;
        void Draw(uint32 vtxCount, uint32 startVtx) override;
        void DrawIndexedIndirect(IRHIBuffer* argsBuf, uint32 off) override;
        void SetViewport(const Viewport& vp) override;
        void SetScissorRect(const Rect& rect) override;
        void ResourceBarrier(uint32 count, const ResourceBarrierDesc* barriers) override;
        void SetConstantBuffer(uint32 set, uint32 binding, IRHIBuffer* buffer, uint64_t offset, uint64_t size) override;
        void SetShaderResource(uint32 set, uint32 binding, IRHITexture* texture) override;
        void Dispatch(uint32_t groupX, uint32_t groupY, uint32_t groupZ) override;
        void SetUnorderedAccess(uint32 slot, IRHIBuffer* buffer) override;
        void SetComputeFloat(const char* name, float value) override;
        void SetComputeVec3(const char* name, float x, float y, float z) override;
        void SetComputeInt(const char* name, int32_t value) override;
        void SetComputeMat4(const char* name,
                            const float* columnMajor16) override;
        uint32_t WriteTimestamp() override;
        bool ResolveTimestampSpan(uint32 beginIdx, uint32 endIdx, double& outMs) override;
        void ResetTimestamps() override;
        CommandListType GetType() const noexcept override;
        ID3D12GraphicsCommandList* GetNativeCommandList();

    private:
        struct Impl;
        std::unique_ptr<Impl> m_Impl;
        friend class D3D12Device;
        friend class D3D12Queue;

        uint32_t AllocateComputeUniform(const char* name, uint32_t count);
    };

    class D3D12Buffer final : public IRHIBuffer {
    public:
        D3D12Buffer();
        ~D3D12Buffer() override;
        uint64_t GetSize() const noexcept override;
        const GPUAllocation& GetAllocation() const noexcept override;
        void* GetNativeResource() const;
        ID3D12Resource* GetD3D12Resource() const;
        uint64_t GetGPUAddress() const;
        void* GetMappedPtr() const noexcept override;
    private:
        struct Impl;
        std::unique_ptr<Impl> m_Impl;
        friend class D3D12Device;
        friend class D3D12CommandList; // tracked resource state on barriers
    };

    class D3D12Texture final : public IRHITexture {
    public:
        D3D12Texture();
        ~D3D12Texture() override;
        uint32_t GetWidth()  const noexcept override;
        uint32_t GetHeight() const noexcept override;
        Format   GetFormat() const noexcept override;
        void* GetNativeResource() const;
    private:
        struct Impl;
        std::unique_ptr<Impl> m_Impl;
        friend class D3D12Device;
        friend class D3D12CommandList;
        friend class D3D12SwapChain;
    };

    class D3D12PipelineState final : public IRHIPipelineState {
    public:
        D3D12PipelineState();
        ~D3D12PipelineState() override;
    private:
        struct Impl;
        std::unique_ptr<Impl> m_Impl;
        friend class D3D12Device;
        friend class D3D12CommandList;
    };
    class D3D12SwapChain final : public IRHISwapChain {
    public:
        D3D12SwapChain();
        ~D3D12SwapChain() override;
        void Present() override;
        void Resize(uint32_t w, uint32_t h) override;
        IRHITexture* GetBackBuffer(uint32_t idx) const override;
        uint32_t GetCurrentBackBufferIndex() const override;
        uint32_t GetBufferCount() const override;
    private:
        struct Impl;
        std::unique_ptr<Impl> m_Impl;
        friend class D3D12Device;
    };

    class D3D12Queue final : public IRHICommandQueue {
    public:
        D3D12Queue();
        ~D3D12Queue() override;
        void ExecuteCommandLists(uint32 count, IRHICommandList** lists) override;
        void WaitIdle() override;
        QueueType GetType() const noexcept override;
    private:
        struct Impl;
        std::unique_ptr<Impl> m_Impl;
        friend class D3D12Device;
    };

} // namespace RHI
} // namespace Engine